import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Controls.ScrollView {
    id: root

    property NotebookDocument document: null
    property string cellId: ""
    property int refreshTick: 0
    property bool configExpanded: true
    property bool scriptExpanded: false
    property string lastSyncedCellId: ""
    property bool pendingImageLinkMode: false

    signal requestExportPlot(int row, string format)
    signal selectCell(int row)

    clip: true
    contentWidth: -1
    Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff

    readonly property int targetRow: {
        void(refreshTick)
        if (!document) return -1
        const preferred = (cellId.length > 0 && document.cells.count > 0) ? Workspace.inspectorCellRow : -1
        return document.cells.findInspectableRow(preferred)
    }

    function hasTargetSelectionRole(roles) {
        for (let i = 0; i < roles.length; ++i) {
            const r = roles[i]
            if (r === CellModel.TypeRole
                    || r === CellModel.CapturedPlotScriptRole
                    || r === CellModel.LinkedPlotCellIdRole
                    || r === CellModel.BoundMathCellIdRole) {
                return true
            }
        }
        return false
    }

    function hasInspectorRelevantRole(roles) {
        for (let i = 0; i < roles.length; ++i) {
            const r = roles[i]
            if (r === CellModel.TypeRole
                    || r === CellModel.ExecutionCountRole
                    || r === CellModel.CapturedPlotScriptRole
                    || r === CellModel.CapturedPlotGeneratedScriptRole
                    || r === CellModel.CapturedPlotSvgPathRole
                    || r === CellModel.CapturedPlotErrorRole
                    || r === CellModel.CapturedPlotRevisionRole
                    || (r >= CellModel.PlotModeRole && r <= CellModel.PlotRevisionRole)
                    || r === CellModel.BoundMathCellIdRole
                    || r === CellModel.BoundAutoUpdateRole
                    || r === CellModel.BoundPlotScriptRole
                    || r === CellModel.LinkedPlotCellIdRole
                    || r === CellModel.LuaOutputRole
                    || r === CellModel.LuaHasValueRole
                    || (r >= CellModel.ImageEmbeddedRole && r <= CellModel.ImageHasContentRole)) {
                return true
            }
        }
        return false
    }

    readonly property var targetCell: {
        void(refreshTick)
        if (!document || targetRow < 0) return null
        return document.cells.getCellMap(targetRow)
    }

    property int symbolsTick: 0
    readonly property int directRow: {
        void(refreshTick)
        if (!document || cellId.length === 0) return -1
        return Workspace.inspectorCellRow
    }
    readonly property var directCell: {
        void(refreshTick)
        if (!document || directRow < 0) return null
        return document.cells.getCellMap(directRow)
    }
    readonly property var ownedSymbols: {
        void(refreshTick)
        void(symbolsTick)
        if (!document) return []
        const active = (directCell && (directCell.cellType === 5 || directCell.cellType === 0))
                       ? directCell : targetCell
        if (!active || active.cellId === undefined) return []
        return document.symbolsForCell(active.cellId)
    }
    readonly property var ownedSymbolsCell: (directCell && (directCell.cellType === 5 || directCell.cellType === 0))
                                            ? directCell : targetCell
    readonly property bool showOwnedSymbols: {
        if (!directCell) return false
        if (directCell.cellType === 5) return true
        return directCell.cellType === 0 && ownedSymbols.length > 0
    }
    readonly property bool isSymbolOnlyCell: showOwnedSymbols
        && !(directCell && targetCell && directCell.cellId === targetCell.cellId
             && (isPlotInspectable || isImageCell))

    readonly property bool isPlotCell: targetCell !== null && targetCell.cellType === 1
    readonly property bool isImageCell: targetCell !== null && targetCell.cellType === 4
    readonly property bool isCapturedMaximaPlot: targetCell !== null && targetCell.cellType === 0
                                                 && Boolean(targetCell.capturedPlotScript && targetCell.capturedPlotScript.length > 0)
    readonly property bool isPlotInspectable: isPlotCell || isCapturedMaximaPlot
    readonly property bool isBoundToMaxima: isPlotCell && Boolean(targetCell.boundMathCellId && targetCell.boundMathCellId.length > 0)
    readonly property bool isRawScriptMode: isPlotCell && !isBoundToMaxima && targetCell.plotMode === "script"
    readonly property bool is3DPlot: targetCell !== null && targetCell.plotMode === "plot3d"
    readonly property bool isParametricOrPolar: targetCell !== null
                                                && (targetCell.plotMode === "parametric" || targetCell.plotMode === "polar")
    readonly property string effectivePlotStyle: {
        if (!targetCell) return AppSettings.defaultPlotStyle
        const st = targetCell.plotStyle || "auto"
        return (st === "auto" || st.length === 0) ? AppSettings.defaultPlotStyle : st
    }
    readonly property color plotCanvasColor: {
        if (effectivePlotStyle === "breeze_light") return "#fcfcfc"
        if (effectivePlotStyle === "breeze_dark") return "#232629"
        if (effectivePlotStyle === "breeze") return Kirigami.Theme.backgroundColor
        return "#ffffff"
    }
    readonly property color plotCanvasPlaceholderColor: {
        if (effectivePlotStyle === "breeze_dark") return "#bdc3c7"
        if (effectivePlotStyle === "breeze") return Kirigami.Theme.disabledTextColor
        return "#555555"
    }
    readonly property int effectivePlotWidth: (targetCell && targetCell.plotWidth > 0)
                                              ? targetCell.plotWidth
                                              : AppSettings.plotWidth
    readonly property int effectivePlotHeight: (targetCell && targetCell.plotHeight > 0)
                                               ? targetCell.plotHeight
                                               : AppSettings.plotHeight
    readonly property bool usingDefaultSize: targetCell ? (targetCell.plotWidth <= 0 && targetCell.plotHeight <= 0) : true

    function handleUndoRedoKey(event) {
        if (event.matches(StandardKey.Undo)) {
            event.accepted = true
            if (root.document && root.document.canUndo) {
                root.document.undo()
            }
            return true
        }
        if (event.matches(StandardKey.Redo)) {
            event.accepted = true
            if (root.document && root.document.canRedo) {
                root.document.redo()
            }
            return true
        }
        return false
    }

    function plotStyleDisplayName(styleId) {
        if (styleId === "breeze") return i18n("System Theme")
        if (styleId === "breeze_light") return i18n("Light")
        if (styleId === "breeze_dark") return i18n("Dark")
        return i18n("Classic Gnuplot")
    }

    function formatRangeNumber(val) {
        if (val === undefined || val === null || isNaN(Number(val))) return "0"
        return Number(Number(val).toFixed(4)).toString()
    }

    function formatRangeDisplay(expr, numVal) {
        if (expr && expr.length > 0) return expr
        return formatRangeNumber(numVal)
    }

    function isPlainNumber(textVal) {
        return /^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/.test(textVal.trim())
    }

    function formatByteSize(bytes) {
        if (bytes < 1024) return i18n("%1 B", Math.round(bytes))
        if (bytes < 1024 * 1024) return i18n("%1 KB", (bytes / 1024).toFixed(1))
        return i18n("%1 MB", (bytes / (1024 * 1024)).toFixed(1))
    }

    function imageDefaultSuffix() {
        const mime = root.targetCell ? (root.targetCell.imageMimeType || "") : ""
        if (mime === "image/jpeg") return "jpg"
        if (mime === "image/svg+xml") return "svg"
        if (mime === "image/webp") return "webp"
        if (mime === "image/gif") return "gif"
        if (mime === "image/bmp") return "bmp"
        return "png"
    }

    function imageFormatLabel(mime) {
        if (mime === "image/jpeg") return "JPEG"
        if (mime === "image/svg+xml") return "SVG"
        if (mime === "image/webp") return "WebP"
        if (mime === "image/gif") return "GIF"
        if (mime === "image/bmp") return "BMP"
        if (mime === "image/png") return "PNG"
        return mime || ""
    }

    function syncFieldsFromModel(forceAll) {
        const c = root.targetCell
        if (!c) {
            lastSyncedCellId = ""
            return
        }
        const cellChanged = forceAll || (lastSyncedCellId !== c.cellId)
        lastSyncedCellId = c.cellId || ""

        if (c.cellType === 4) {
            if (cellChanged || !imageCaptionField.activeFocus) {
                imageCaptionField.text = c.imageCaption || ""
            }
            return
        }

        if (cellChanged || !titleField.activeFocus) titleField.text = c.plotTitle || ""
        if (cellChanged || !xLabelField.activeFocus) xLabelField.text = c.plotXLabel || ""
        if (cellChanged || !yLabelField.activeFocus) yLabelField.text = c.plotYLabel || ""
        if (cellChanged || !zLabelField.activeFocus) zLabelField.text = c.plotZLabel || ""
        if (cellChanged || !xMinField.activeFocus) xMinField.text = formatRangeDisplay(c.plotXMinExpr, c.plotXMin)
        if (cellChanged || !xMaxField.activeFocus) xMaxField.text = formatRangeDisplay(c.plotXMaxExpr, c.plotXMax)
        if (cellChanged || !yMinField.activeFocus) yMinField.text = formatRangeDisplay(c.plotYMinExpr, c.plotYMin)
        if (cellChanged || !yMaxField.activeFocus) yMaxField.text = formatRangeDisplay(c.plotYMaxExpr, c.plotYMax)
        if (cellChanged || !tMinField.activeFocus) tMinField.text = formatRangeDisplay(c.plotTMinExpr, c.plotTMin)
        if (cellChanged || !tMaxField.activeFocus) tMaxField.text = formatRangeDisplay(c.plotTMaxExpr, c.plotTMax)
    }

    function commitFieldIfChanged(fieldName, newVal, currentVal) {
        if (!root.document || root.targetRow < 0) return
        if (newVal !== currentVal) {
            root.document.cells.updatePlotField(root.targetRow, fieldName, newVal)
        }
    }

    function commitRangeField(exprFieldName, numFieldName, textVal, currentExpr, currentNum) {
        if (!root.document || root.targetRow < 0) return false
        const trimmed = textVal.trim()
        if (!trimmed || trimmed === formatRangeDisplay(currentExpr, currentNum)) return false
        if (isPlainNumber(trimmed)) {
            const parsed = Number(trimmed)
            if (isFinite(parsed) && (currentExpr || parsed !== Number(currentNum))) {
                root.document.cells.updatePlotField(root.targetRow, numFieldName, parsed)
                return true
            }
        } else if (!root.isBoundToMaxima && !root.isCapturedMaximaPlot) {
            root.document.cells.updatePlotField(root.targetRow, exprFieldName, trimmed)
            return true
        }
        return false
    }

    function applyAndRender(automatic = false) {
        if (!root.document || root.targetRow < 0 || !root.targetCell) return
        const c = root.targetCell

        if (!root.isRawScriptMode) {
            commitFieldIfChanged("title", titleField.text, c.plotTitle || "")
            commitFieldIfChanged("xLabel", xLabelField.text, c.plotXLabel || "")
            commitFieldIfChanged("yLabel", yLabelField.text, c.plotYLabel || "")
            if (root.is3DPlot) {
                commitFieldIfChanged("zLabel", zLabelField.text, c.plotZLabel || "")
            }
            if (root.isParametricOrPolar) {
                commitRangeField("tMinExpr", "tMin", tMinField.text, c.plotTMinExpr, c.plotTMin)
                commitRangeField("tMaxExpr", "tMax", tMaxField.text, c.plotTMaxExpr, c.plotTMax)
            }
            if (!root.isParametricOrPolar || !c.plotAutoY) {
                commitRangeField("xMinExpr", "xMin", xMinField.text, c.plotXMinExpr, c.plotXMin)
                commitRangeField("xMaxExpr", "xMax", xMaxField.text, c.plotXMaxExpr, c.plotXMax)
            }
            if (!c.plotAutoY) {
                commitRangeField("yMinExpr", "yMin", yMinField.text, c.plotYMinExpr, c.plotYMin)
                commitRangeField("yMaxExpr", "yMax", yMaxField.text, c.plotYMaxExpr, c.plotYMax)
            }
            if (root.isPlotCell && !root.isBoundToMaxima) {
                commitFieldIfChanged("samples", samplesSpin.value, c.plotSamples)
            }
            if (root.is3DPlot) {
                commitFieldIfChanged("viewRotX", rotXSpin.value, c.plotViewRotX)
                commitFieldIfChanged("viewRotZ", rotZSpin.value, c.plotViewRotZ)
            }
        }
        if (!root.usingDefaultSize) {
            commitFieldIfChanged("width", widthSpin.value, c.plotWidth)
            commitFieldIfChanged("height", heightSpin.value, c.plotHeight)
        }

        autoRenderTimer.stop()
        if (automatic) root.document.redrawPlotCell(root.targetRow)
        else root.document.renderPlotCell(root.targetRow)
    }

    function scheduleAutoRender() {
        if (AppSettings.plotConfigAutoUpdate) {
            autoRenderTimer.restart()
        }
    }

    function triggerAutoRenderNow() {
        if (AppSettings.plotConfigAutoUpdate) {
            applyAndRender(true)
        }
    }

    Timer {
        id: autoRenderTimer
        interval: 350
        repeat: false
        onTriggered: root.applyAndRender(true)
    }

    onTargetRowChanged: autoRenderTimer.stop()
    onCellIdChanged: autoRenderTimer.stop()
    onDocumentChanged: autoRenderTimer.stop()
    onTargetCellChanged: syncFieldsFromModel(false)
    Component.onCompleted: syncFieldsFromModel(true)

    Connections {
        target: root.document
        function onUndoRedoPerformed() {
            autoRenderTimer.stop()
            root.syncFieldsFromModel(true)
        }
        function onActivePageChanged() {
            autoRenderTimer.stop()
            root.refreshTick++
        }
        function onPlotUpdated() { root.refreshTick++ }
        function onDirtyChanged() { root.refreshTick++ }
        function onSymbolsChanged() { root.symbolsTick++ }
    }

    Connections {
        target: root.document ? root.document.cells : null
        function onDataChanged(topLeft, bottomRight, roles) {
            if (roles && roles.length > 0 && !root.hasInspectorRelevantRole(roles)) {
                return
            }
            const matchesTarget = root.targetRow >= 0 && topLeft && bottomRight
                                  && topLeft.row <= root.targetRow && bottomRight.row >= root.targetRow
            const matchesDirect = root.directRow >= 0 && topLeft && bottomRight
                                  && topLeft.row <= root.directRow && bottomRight.row >= root.directRow
            if (roles && roles.length > 0 && !root.hasTargetSelectionRole(roles)
                    && !matchesTarget && !matchesDirect) {
                return
            }
            root.refreshTick++
        }
        function onCountChanged() { root.refreshTick++ }
        function onRowsMoved() {
            autoRenderTimer.stop()
            root.refreshTick++
        }
        function onModelReset() {
            autoRenderTimer.stop()
            root.refreshTick++
        }
    }

    FileDialog {
        id: openImageDialog
        title: root.pendingImageLinkMode ? i18n("Link Image File") : i18n("Choose Image")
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
            if (root.document && root.targetRow >= 0 && root.isImageCell) {
                root.document.setImageFromUrl(root.targetRow, selectedFile, !root.pendingImageLinkMode)
            }
        }
    }

    FileDialog {
        id: linkImageSaveDialog
        title: i18n("Save and Link Image")
        fileMode: FileDialog.SaveFile
        defaultSuffix: root.imageDefaultSuffix()
        nameFilters: [
            i18n("Image (*.%1)", defaultSuffix),
            i18n("All files (*)")
        ]
        onAccepted: {
            if (root.document && root.targetRow >= 0 && root.isImageCell) {
                root.document.convertImageToLinkedUrl(root.targetRow, selectedFile)
            }
        }
    }

    FileDialog {
        id: exportImageDialog
        title: i18n("Save Image As")
        fileMode: FileDialog.SaveFile
        defaultSuffix: root.imageDefaultSuffix()
        nameFilters: [
            i18n("Image (*.%1)", defaultSuffix),
            i18n("All files (*)")
        ]
        onAccepted: {
            if (root.targetRow >= 0 && root.isImageCell) {
                Workspace.exportCellImageUrl(root.targetRow, selectedFile)
            }
        }
    }

    ColumnLayout {
        width: root.availableWidth
        spacing: Kirigami.Units.mediumSpacing

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.smallSpacing
            visible: root.showOwnedSymbols

            RowLayout {
                Layout.fillWidth: true
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 4
                    text: i18n("Owned Symbols")
                }
                Controls.Label {
                    text: root.ownedSymbolsCell && root.ownedSymbolsCell.cellType === 5
                          ? i18n("Lua Cell") : i18n("Math Cell")
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
                Controls.Label {
                    visible: root.ownedSymbolsCell !== null
                    text: root.ownedSymbolsCell
                          ? i18n("[%1]", root.ownedSymbolsCell.executionCount > 0
                                          ? root.ownedSymbolsCell.executionCount : " ")
                          : ""
                    font.family: Kirigami.Theme.fixedWidthFont.family
                    font.bold: true
                    color: Kirigami.Theme.highlightColor
                }
            }

            Controls.Label {
                Layout.fillWidth: true
                visible: root.ownedSymbols.length === 0
                wrapMode: Text.WordWrap
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
                text: i18n("No shared symbols defined by this cell yet. Assign a global or call smax.set(name, value).")
            }

            Repeater {
                model: root.ownedSymbols
                delegate: Controls.ItemDelegate {
                    id: ownedSymbolItem
                    required property var modelData
                    Layout.fillWidth: true
                    onClicked: {
                        if (root.document && root.ownedSymbolsCell) {
                            const row = root.document.cells.rowOfId(root.ownedSymbolsCell.cellId)
                            if (row >= 0) {
                                root.selectCell(row)
                            }
                        }
                    }
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.smallSpacing
                        Controls.Label {
                            text: ownedSymbolItem.modelData.name
                            font.family: Kirigami.Theme.fixedWidthFont.family
                            font.bold: true
                            color: Kirigami.Theme.highlightColor
                        }
                        Controls.Label {
                            Layout.fillWidth: true
                            text: "= " + String(ownedSymbolItem.modelData.value).replace(/\s*\n\s*/g, " ")
                            font.family: Kirigami.Theme.fixedWidthFont.family
                            font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                            elide: Text.ElideRight
                            maximumLineCount: 1
                            color: Kirigami.Theme.textColor
                        }
                        Rectangle {
                            implicitWidth: originLabel.implicitWidth + 8
                            implicitHeight: originLabel.implicitHeight + 2
                            radius: 3
                            color: Qt.rgba((ownedSymbolItem.modelData.origin === "lua"
                                            ? Kirigami.Theme.positiveTextColor
                                            : Kirigami.Theme.neutralTextColor).r,
                                           (ownedSymbolItem.modelData.origin === "lua"
                                            ? Kirigami.Theme.positiveTextColor
                                            : Kirigami.Theme.neutralTextColor).g,
                                           (ownedSymbolItem.modelData.origin === "lua"
                                            ? Kirigami.Theme.positiveTextColor
                                            : Kirigami.Theme.neutralTextColor).b,
                                           0.16)
                            Controls.Label {
                                id: originLabel
                                anchors.centerIn: parent
                                text: ownedSymbolItem.modelData.origin || ""
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                font.pointSize: Math.max(8, Kirigami.Theme.smallFont.pointSize - 1)
                                color: ownedSymbolItem.modelData.origin === "lua"
                                       ? Kirigami.Theme.positiveTextColor
                                       : Kirigami.Theme.neutralTextColor
                            }
                        }
                    }
                }
            }

            Kirigami.Separator { Layout.fillWidth: true }
        }

        Kirigami.PlaceholderMessage {
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.gridUnit * 3
            visible: root.targetCell === null && !root.showOwnedSymbols
            icon.name: "document-properties"
            text: i18n("No Cell Selected")
            explanation: i18n("Select a Gnuplot cell, an Image cell, or run plot2d/plot3d in a Math cell to inspect and configure it here.")
            helpfulAction: Kirigami.Action {
                text: i18n("Add Gnuplot Cell")
                icon.name: "list-add"
                onTriggered: {
                    if (root.document) {
                        const id = root.document.addPlotCell()
                        Workspace.setInspectorCellId(id)
                    }
                }
            }
        }

        // Image Cell Inspector
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.margins: Kirigami.Units.smallSpacing
            visible: root.isImageCell && !root.isSymbolOnlyCell
            spacing: Kirigami.Units.smallSpacing

            // Header bar
            RowLayout {
                Layout.fillWidth: true
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 4
                    elide: Text.ElideRight
                    text: {
                        if (!root.targetCell) return ""
                        const cap = (root.targetCell.imageCaption || "").trim()
                        return cap.length > 0 ? cap : i18n("Image Cell")
                    }
                }
                Controls.ToolButton {
                    visible: root.targetCell !== null && Boolean(root.targetCell.imageHasContent) && !Boolean(root.targetCell.imageEmbedded)
                    icon.name: "view-refresh"
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Reload linked image from disk")
                    onClicked: if (root.document && root.targetRow >= 0) root.document.refreshImageCell(root.targetRow)
                }
            }

            // Empty image cell actions
            ColumnLayout {
                Layout.fillWidth: true
                visible: root.targetCell !== null && !Boolean(root.targetCell.imageHasContent)
                spacing: Kirigami.Units.smallSpacing

                Controls.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                    text: i18n("This image cell is empty. Choose a file, link an external image, or paste from the clipboard.")
                }

                Controls.Button {
                    Layout.fillWidth: true
                    icon.name: "document-open"
                    text: i18n("Choose Image…")
                    onClicked: {
                        root.pendingImageLinkMode = false
                        openImageDialog.open()
                    }
                }

                Controls.Button {
                    Layout.fillWidth: true
                    icon.name: "insert-link"
                    text: i18n("Link File…")
                    onClicked: {
                        root.pendingImageLinkMode = true
                        openImageDialog.open()
                    }
                }

                Controls.Button {
                    Layout.fillWidth: true
                    icon.name: "edit-paste"
                    text: i18n("Paste from Clipboard")
                    onClicked: if (root.document && root.targetRow >= 0) root.document.pasteImageFromClipboard(root.targetRow)
                }
            }

            // Populated image cell actions & options
            ColumnLayout {
                Layout.fillWidth: true
                visible: root.targetCell !== null && Boolean(root.targetCell.imageHasContent)
                spacing: Kirigami.Units.smallSpacing

                // Copy & Save row
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Button {
                        Layout.fillWidth: true
                        icon.name: "edit-copy"
                        text: i18n("Copy Image")
                        enabled: root.targetCell !== null && Boolean(root.targetCell.imagePreviewPath && root.targetCell.imagePreviewPath.length > 0)
                        onClicked: Workspace.copyCellImage(root.targetRow)
                    }
                    Controls.Button {
                        Layout.fillWidth: true
                        icon.name: "document-save"
                        text: i18n("Save Image…")
                        enabled: root.targetCell !== null && Boolean(root.targetCell.imagePreviewPath && root.targetCell.imagePreviewPath.length > 0)
                        onClicked: exportImageDialog.open()
                    }
                }

                // Replace & Paste row
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Button {
                        Layout.fillWidth: true
                        icon.name: "document-open"
                        text: i18n("Replace…")
                        onClicked: {
                            root.pendingImageLinkMode = root.targetCell ? !Boolean(root.targetCell.imageEmbedded) : false
                            openImageDialog.open()
                        }
                    }
                    Controls.Button {
                        Layout.fillWidth: true
                        icon.name: "edit-paste"
                        text: i18n("Paste")
                        onClicked: if (root.document && root.targetRow >= 0) root.document.pasteImageFromClipboard(root.targetRow)
                    }
                }

                // Image metadata summary
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: imageMetaLabel.implicitHeight + Kirigami.Units.smallSpacing * 2
                    radius: Kirigami.Units.cornerRadius
                    color: Kirigami.Theme.alternateBackgroundColor
                    border.width: 1
                    border.color: Qt.rgba(Kirigami.Theme.disabledTextColor.r, Kirigami.Theme.disabledTextColor.g, Kirigami.Theme.disabledTextColor.b, 0.35)

                    Controls.Label {
                        id: imageMetaLabel
                        anchors.fill: parent
                        anchors.margins: Kirigami.Units.smallSpacing
                        font: Kirigami.Theme.smallFont
                        color: Kirigami.Theme.disabledTextColor
                        wrapMode: Text.WordWrap
                        text: {
                            if (!root.targetCell) return ""
                            const parts = []
                            const fmt = root.imageFormatLabel(root.targetCell.imageMimeType || "")
                            if (fmt.length > 0) parts.push(fmt)
                            const w = Number(root.targetCell.imageNaturalWidth || 0)
                            const h = Number(root.targetCell.imageNaturalHeight || 0)
                            if (w > 0 && h > 0) parts.push(i18n("%1 × %2 px", w, h))
                            const sz = Number(root.targetCell.imageByteSize || 0)
                            if (sz > 0) parts.push(root.formatByteSize(sz))
                            return parts.join(" · ")
                        }
                    }
                }

                Kirigami.Separator {
                    Layout.fillWidth: true
                    Layout.topMargin: Kirigami.Units.smallSpacing
                }

                // Display section
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 5
                    text: i18n("Display")
                }

                Controls.Label {
                    text: i18n("Caption:")
                    font: Kirigami.Theme.smallFont
                }

                Controls.TextField {
                    id: imageCaptionField
                    Layout.fillWidth: true
                    placeholderText: i18n("Optional caption shown below the image and in exports")
                    onTextEdited: {
                        if (root.document && root.targetRow >= 0 && root.isImageCell) {
                            root.document.setImageCaption(root.targetRow, text)
                        }
                    }
                    Keys.onPressed: (event) => root.handleUndoRedoKey(event)
                }

                // Width controls
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        text: i18n("Width:")
                        font: Kirigami.Theme.smallFont
                    }

                    Item { Layout.fillWidth: true }

                    Controls.CheckBox {
                        text: i18n("Auto")
                        checked: root.targetCell ? (Number(root.targetCell.imageWidthPercent || 0) === 0) : true
                        onToggled: {
                            if (root.document && root.targetRow >= 0 && root.isImageCell) {
                                root.document.setImageWidthPercent(root.targetRow, checked ? 0 : 75)
                            }
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Slider {
                        Layout.fillWidth: true
                        enabled: root.targetCell !== null && Number(root.targetCell.imageWidthPercent || 0) > 0
                        from: 10
                        to: 100
                        stepSize: 5
                        value: (root.targetCell && Number(root.targetCell.imageWidthPercent || 0) > 0)
                               ? Number(root.targetCell.imageWidthPercent)
                               : 100
                        onMoved: {
                            if (root.document && root.targetRow >= 0 && root.isImageCell) {
                                root.document.setImageWidthPercent(root.targetRow, Math.round(value))
                            }
                        }
                    }

                    Controls.SpinBox {
                        enabled: root.targetCell !== null && Number(root.targetCell.imageWidthPercent || 0) > 0
                        from: 10
                        to: 100
                        stepSize: 5
                        value: (root.targetCell && Number(root.targetCell.imageWidthPercent || 0) > 0)
                               ? Number(root.targetCell.imageWidthPercent)
                               : 100
                        textFromValue: function(val) { return val + "%" }
                        valueFromText: function(txt) { return parseInt(txt) || 100 }
                        onValueModified: {
                            if (root.document && root.targetRow >= 0 && root.isImageCell) {
                                root.document.setImageWidthPercent(root.targetRow, value)
                            }
                        }
                    }
                }

                Controls.ButtonGroup { id: alignmentButtons }

                // Alignment controls
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        text: i18n("Alignment:")
                        font: Kirigami.Theme.smallFont
                    }

                    Item { Layout.fillWidth: true }

                    RowLayout {
                        spacing: 2
                        Controls.ToolButton {
                            icon.name: "format-justify-left"
                            checkable: true
                            Controls.ButtonGroup.group: alignmentButtons
                            checked: root.targetCell !== null && root.targetCell.imageAlignment === "left"
                            display: Controls.AbstractButton.IconOnly
                            Accessible.name: Controls.ToolTip.text
                            Controls.ToolTip.visible: hovered || activeFocus
                            Controls.ToolTip.text: i18n("Align left")
                            onClicked: if (root.document && root.targetRow >= 0 && root.isImageCell) root.document.setImageAlignment(root.targetRow, "left")
                        }
                        Controls.ToolButton {
                            icon.name: "format-justify-center"
                            checkable: true
                            Controls.ButtonGroup.group: alignmentButtons
                            checked: root.targetCell !== null && root.targetCell.imageAlignment !== "left" && root.targetCell.imageAlignment !== "right"
                            display: Controls.AbstractButton.IconOnly
                            Accessible.name: Controls.ToolTip.text
                            Controls.ToolTip.visible: hovered || activeFocus
                            Controls.ToolTip.text: i18n("Align center")
                            onClicked: if (root.document && root.targetRow >= 0 && root.isImageCell) root.document.setImageAlignment(root.targetRow, "center")
                        }
                        Controls.ToolButton {
                            icon.name: "format-justify-right"
                            checkable: true
                            Controls.ButtonGroup.group: alignmentButtons
                            checked: root.targetCell !== null && root.targetCell.imageAlignment === "right"
                            display: Controls.AbstractButton.IconOnly
                            Accessible.name: Controls.ToolTip.text
                            Controls.ToolTip.visible: hovered || activeFocus
                            Controls.ToolTip.text: i18n("Align right")
                            onClicked: if (root.document && root.targetRow >= 0 && root.isImageCell) root.document.setImageAlignment(root.targetRow, "right")
                        }
                    }
                }

                Kirigami.Separator {
                    Layout.fillWidth: true
                    Layout.topMargin: Kirigami.Units.smallSpacing
                }

                // Storage section
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 5
                    text: i18n("Storage")
                }

                Controls.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WrapAnywhere
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                    text: {
                        if (!root.targetCell) return ""
                        return Boolean(root.targetCell.imageEmbedded)
                               ? i18n("Embedded in notebook (%1)", root.formatByteSize(Number(root.targetCell.imageByteSize || 0)))
                               : i18n("Linked file: %1", root.targetCell.imageFilePath || "")
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: root.targetCell !== null && !Boolean(root.targetCell.imageEmbedded)
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Button {
                        Layout.fillWidth: true
                        text: i18n("Reload")
                        icon.name: "view-refresh"
                        onClicked: if (root.document && root.targetRow >= 0 && root.isImageCell) root.document.refreshImageCell(root.targetRow)
                    }
                    Controls.Button {
                        Layout.fillWidth: true
                        text: i18n("Embed")
                        icon.name: "document-import"
                        Controls.ToolTip.visible: hovered
                        Controls.ToolTip.text: i18n("Embed image inside the notebook file")
                        onClicked: if (root.document && root.targetRow >= 0 && root.isImageCell) root.document.convertImageToEmbedded(root.targetRow)
                    }
                }

                Controls.Button {
                    Layout.fillWidth: true
                    visible: root.targetCell !== null && Boolean(root.targetCell.imageEmbedded)
                    text: i18n("Link to File…")
                    icon.name: "insert-link"
                    onClicked: linkImageSaveDialog.open()
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.margins: Kirigami.Units.smallSpacing
            visible: root.isPlotInspectable && !root.isSymbolOnlyCell
            spacing: Kirigami.Units.smallSpacing

            // Header bar
            RowLayout {
                Layout.fillWidth: true
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 4
                    elide: Text.ElideRight
                    text: {
                        if (!root.targetCell) return ""
                        if (root.targetCell.plotTitle && root.targetCell.plotTitle.length > 0) {
                            return root.targetCell.plotTitle
                        }
                        if (root.targetCell.cellType === 1) {
                            return root.targetCell.plotExpressions || i18n("Gnuplot Cell")
                        }
                        return i18n("Maxima Plot [%i%1]", root.targetCell.executionCount || 0)
                    }
                }
                Controls.ToolButton {
                    icon.name: "view-refresh"
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Apply changes and re-render plot")
                    onClicked: root.applyAndRender()
                }
            }

            // Copy buttons
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Controls.Button {
                    Layout.fillWidth: true
                    icon.name: "document-export"
                    text: i18n("Copy SVG")
                    enabled: AppSettings.gnuplotAvailable
                    onClicked: Workspace.copyCellPlot(root.targetRow, "svg")
                }
                Controls.Button {
                    Layout.fillWidth: true
                    icon.name: "image-x-generic"
                    text: i18n("Copy PNG")
                    enabled: AppSettings.gnuplotAvailable
                    onClicked: Workspace.copyCellPlot(root.targetRow, "png")
                }
            }

            // Export buttons
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Controls.Button {
                    Layout.fillWidth: true
                    icon.name: "document-export"
                    text: i18n("Export SVG")
                    enabled: AppSettings.gnuplotAvailable
                    onClicked: root.requestExportPlot(root.targetRow, "svg")
                }
                Controls.Button {
                    Layout.fillWidth: true
                    icon.name: "image-x-generic"
                    text: i18n("Export PNG")
                    enabled: AppSettings.gnuplotAvailable
                    onClicked: root.requestExportPlot(root.targetRow, "png")
                }
            }

            // Contextual Maxima extract / bound banner
            Rectangle {
                Layout.fillWidth: true
                visible: root.isCapturedMaximaPlot || root.isBoundToMaxima
                implicitHeight: linkBannerCol.implicitHeight + Kirigami.Units.smallSpacing * 2
                radius: Kirigami.Units.cornerRadius
                color: Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.08)
                border.width: 1
                border.color: Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.35)

                ColumnLayout {
                    id: linkBannerCol
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    spacing: Kirigami.Units.smallSpacing

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing

                        Kirigami.Icon {
                            source: root.isBoundToMaxima ? "link" : "office-chart-line"
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: Kirigami.Units.iconSizes.small
                        }
                        Controls.Label {
                            Layout.fillWidth: true
                            font: Kirigami.Theme.smallFont
                            wrapMode: Text.WordWrap
                            text: {
                                if (root.isBoundToMaxima) {
                                    return i18n("Bound to Maxima evaluation")
                                }
                                if (root.targetCell && root.targetCell.linkedPlotCellId && root.targetCell.linkedPlotCellId.length > 0) {
                                    return i18n("Extracted to linked Gnuplot cell")
                                }
                                return i18n("Inline Maxima plot")
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.isCapturedMaximaPlot
                        spacing: Kirigami.Units.smallSpacing

                        Controls.Button {
                            Layout.fillWidth: true
                            visible: !(root.targetCell && root.targetCell.linkedPlotCellId && root.targetCell.linkedPlotCellId.length > 0)
                            icon.name: "window-duplicate"
                            text: i18n("Extract to Plot Cell")
                            font: Kirigami.Theme.smallFont
                            onClicked: {
                                if (!root.document || root.targetRow < 0) return
                                const newId = root.document.extractMaximaPlotToCell(root.targetRow)
                                if (newId.length > 0) {
                                    Workspace.setInspectorCellId(newId)
                                    const r = root.document.cells.rowOfId(newId)
                                    if (r >= 0) root.selectCell(r)
                                }
                            }
                        }
                        Controls.Button {
                            Layout.fillWidth: true
                            visible: Boolean(root.targetCell && root.targetCell.linkedPlotCellId && root.targetCell.linkedPlotCellId.length > 0)
                            icon.name: "go-down"
                            text: i18n("Open Linked Plot Cell")
                            font: Kirigami.Theme.smallFont
                            onClicked: {
                                if (!root.document || !root.targetCell) return
                                const lid = root.targetCell.linkedPlotCellId
                                Workspace.setInspectorCellId(lid)
                                const r = root.document.cells.rowOfId(lid)
                                if (r >= 0) root.selectCell(r)
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.isBoundToMaxima
                        spacing: Kirigami.Units.smallSpacing

                        Controls.CheckBox {
                            text: i18n("Auto-update")
                            font: Kirigami.Theme.smallFont
                            checked: root.targetCell ? Boolean(root.targetCell.boundAutoUpdate) : true
                            onToggled: if (root.document && root.targetRow >= 0) {
                                root.document.cells.updatePlotField(root.targetRow, "boundAutoUpdate", checked)
                            }
                        }
                        Item { Layout.fillWidth: true }
                        Controls.ToolButton {
                            icon.name: "go-up"
                            text: i18n("Focus Math Cell")
                            display: Controls.AbstractButton.TextBesideIcon
                            font: Kirigami.Theme.smallFont
                            onClicked: {
                                if (!root.document || !root.targetCell) return
                                const r = root.document.cells.rowOfId(root.targetCell.boundMathCellId)
                                if (r >= 0) root.selectCell(r)
                            }
                        }
                    }

                    Controls.Button {
                        Layout.fillWidth: true
                        visible: root.isBoundToMaxima
                        icon.name: "unlock"
                        text: i18n("Make Independent")
                        font: Kirigami.Theme.smallFont
                        onClicked: if (root.document && root.targetRow >= 0) {
                            root.document.unbindPlotCell(root.targetRow)
                        }
                    }
                }
            }

            // Plot preview canvas
            Rectangle {
                Layout.fillWidth: true
                // Derive height from the outer ScrollView width (not availableWidth / this.width)
                // so toggling the vertical scrollbar cannot shrink the preview and cause a size-flashing loop.
                implicitHeight: Math.max(
                    Kirigami.Units.gridUnit * 10,
                    Math.min(
                        Kirigami.Units.gridUnit * 22,
                        Math.round((root.width > 0 ? Math.max(1, root.width - Kirigami.Units.smallSpacing * 2) : 320) * (root.effectivePlotHeight / Math.max(1, root.effectivePlotWidth)))
                    )
                )
                radius: Kirigami.Units.cornerRadius
                color: root.plotCanvasColor
                border.width: 1
                border.color: Kirigami.Theme.disabledTextColor

                readonly property string svgPath: {
                    if (!root.targetCell) return ""
                    return root.targetCell.cellType === 1
                           ? (root.targetCell.plotSvgPath || "")
                           : (root.targetCell.capturedPlotSvgPath || "")
                }
                readonly property int svgRev: {
                    if (!root.targetCell) return 0
                    return root.targetCell.cellType === 1
                           ? (root.targetCell.plotRevision || 0)
                           : (root.targetCell.capturedPlotRevision || 0)
                }

                Image {
                    id: inspectorPlotImage
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    visible: parent.svgPath.length > 0
                    fillMode: Image.PreserveAspectFit
                    cache: true
                    asynchronous: true
                    smooth: true
                    readonly property int desiredSourceWidth: Math.max(root.effectivePlotWidth, Math.round(width * Screen.devicePixelRatio))
                    property int debouncedSourceWidth: root.effectivePlotWidth
                    onDesiredSourceWidthChanged: inspectorPlotResizeTimer.restart()
                    Timer {
                        id: inspectorPlotResizeTimer
                        interval: 120
                        repeat: false
                        onTriggered: inspectorPlotImage.debouncedSourceWidth = inspectorPlotImage.desiredSourceWidth
                    }
                    PlotTraceOverlay {
                        document: root.document
                        cellId: root.targetCell ? root.targetCell.cellId : ""
                        revision: inspectorPlotImage.parent.svgRev
                    }

                    sourceSize.width: debouncedSourceWidth
                    source: parent.svgPath.length > 0
                            ? (AppSettings.localFileUrl(parent.svgPath) + "?v=" + parent.svgRev)
                            : ""
                }

                Controls.Label {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.largeSpacing * 2
                    visible: parent.svgPath.length > 0 && inspectorPlotImage.status === Image.Error
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.negativeTextColor
                    text: i18n("Failed to load plot image.")
                }

                Controls.Label {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.largeSpacing * 2
                    visible: parent.svgPath.length === 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    color: root.plotCanvasPlaceholderColor
                    text: AppSettings.gnuplotAvailable
                          ? (AppSettings.plotConfigAutoUpdate
                             ? i18n("Click Re-render to display the chart.")
                             : i18n("Click Apply & Plot to display the chart."))
                          : i18n("Gnuplot is not installed. Configure Gnuplot in Settings to render graphics.")
                }
            }

            // Interactive zoom / pan / 3D rotation / reset controls
            Flow {
                objectName: "inspectorPlotNavFlow"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.maximumWidth: Math.max(0, root.availableWidth - Kirigami.Units.smallSpacing * 2)
                visible: root.targetCell !== null && !root.isRawScriptMode
                spacing: Kirigami.Units.smallSpacing

                Controls.ToolButton {
                    objectName: "inspectorZoomInButton"
                    icon.name: "zoom-in"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Zoom in")
                    onClicked: root.document.zoomPlotCell(root.targetRow, 0.7)
                }
                Controls.ToolButton {
                    objectName: "inspectorZoomOutButton"
                    icon.name: "zoom-out"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Zoom out")
                    onClicked: root.document.zoomPlotCell(root.targetRow, 1.4)
                }
                Controls.ToolButton {
                    objectName: "inspectorPanLeftButton"
                    icon.name: "go-previous"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Pan left")
                    onClicked: root.document.panPlotCell(root.targetRow, -0.2, 0.0)
                }
                Controls.ToolButton {
                    objectName: "inspectorPanRightButton"
                    icon.name: "go-next"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Pan right")
                    onClicked: root.document.panPlotCell(root.targetRow, 0.2, 0.0)
                }
                Controls.ToolButton {
                    objectName: "inspectorRotateLeftButton"
                    icon.name: "object-rotate-left"
                    display: Controls.AbstractButton.IconOnly
                    visible: root.is3DPlot
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Rotate 3D view left")
                    onClicked: root.document.rotatePlot3D(root.targetRow, 0, -15)
                }
                Controls.ToolButton {
                    objectName: "inspectorRotateRightButton"
                    icon.name: "object-rotate-right"
                    display: Controls.AbstractButton.IconOnly
                    visible: root.is3DPlot
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Rotate 3D view right")
                    onClicked: root.document.rotatePlot3D(root.targetRow, 0, 15)
                }
                Controls.ToolButton {
                    objectName: "inspectorRotateUpButton"
                    icon.name: "go-up"
                    display: Controls.AbstractButton.IconOnly
                    visible: root.is3DPlot
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Rotate 3D view up")
                    onClicked: root.document.rotatePlot3D(root.targetRow, -10, 0)
                }
                Controls.ToolButton {
                    objectName: "inspectorRotateDownButton"
                    icon.name: "go-down"
                    display: Controls.AbstractButton.IconOnly
                    visible: root.is3DPlot
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Rotate 3D view down")
                    onClicked: root.document.rotatePlot3D(root.targetRow, 10, 0)
                }
                Controls.ToolButton {
                    objectName: "inspectorResetViewButton"
                    icon.name: "zoom-original"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: i18n("Reset view")
                    onClicked: root.document.resetPlotView(root.targetRow)
                }
            }

            // Collapsible Plot Configuration header + Auto-update toggle.
            // Positions are explicit: a RowLayout keeps the header button at its
            // implicit width, which made the toggle overlap the header text and
            // overflow a narrow panel (issue #140). When both no longer fit side by
            // side, the toggle moves onto its own row below the header.
            Item {
                id: configHeaderRow
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing

                // The plot section keeps a minimum width of its own, so cap this row
                // to the visible panel width and let the title elide.
                readonly property real visibleWidth: Math.min(width, root.availableWidth - 2 * Kirigami.Units.smallSpacing)
                readonly property bool stacked: configHeaderButton.implicitWidth + Kirigami.Units.smallSpacing
                                               + autoUpdateCheck.implicitWidth > visibleWidth
                implicitHeight: stacked
                                ? configHeaderButton.implicitHeight + Kirigami.Units.smallSpacing + autoUpdateCheck.implicitHeight
                                : Math.max(configHeaderButton.implicitHeight, autoUpdateCheck.implicitHeight)
                height: implicitHeight

                Controls.ToolButton {
                    id: configHeaderButton
                    flat: true
                    width: configHeaderRow.stacked
                           ? configHeaderRow.visibleWidth
                           : Math.max(0, configHeaderRow.visibleWidth - Kirigami.Units.smallSpacing - autoUpdateCheck.implicitWidth)
                    height: implicitHeight
                    onClicked: root.configExpanded = !root.configExpanded

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.smallSpacing
                        Kirigami.Icon {
                            source: root.configExpanded ? "go-down" : "go-next"
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: Kirigami.Units.iconSizes.small
                        }
                        Kirigami.Heading {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            level: 5
                            elide: Text.ElideRight
                            text: i18n("Plot Configuration")
                        }
                    }
                }

                Controls.CheckBox {
                    id: autoUpdateCheck
                    x: configHeaderRow.stacked ? 0 : configHeaderRow.visibleWidth - width
                    y: configHeaderRow.stacked
                       ? configHeaderButton.implicitHeight + Kirigami.Units.smallSpacing
                       : (configHeaderRow.height - height) / 2
                    text: i18n("Auto-update")
                    font: Kirigami.Theme.smallFont
                    checked: AppSettings.plotConfigAutoUpdate
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Automatically re-render the plot when configuration changes")
                    onToggled: {
                        AppSettings.plotConfigAutoUpdate = checked
                        if (checked) {
                            root.triggerAutoRenderNow()
                        } else {
                            autoRenderTimer.stop()
                        }
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.configExpanded && root.targetCell !== null
                spacing: Kirigami.Units.smallSpacing

                // Styling & Size
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: Kirigami.Units.smallSpacing
                    rowSpacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        text: i18n("Editor style:")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.ComboBox {
                        id: styleCombo
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        readonly property var styleIds: ["auto", "breeze", "breeze_light", "breeze_dark", "gnuplot"]
                        model: [
                            i18n("Follow Default (%1)", root.plotStyleDisplayName(AppSettings.defaultPlotStyle)),
                            i18n("System Theme"),
                            i18n("Light"),
                            i18n("Dark"),
                            i18n("Classic Gnuplot")
                        ]
                        currentIndex: {
                            const s = root.targetCell ? (root.targetCell.plotStyle || "auto") : "auto"
                            const idx = styleIds.indexOf(s)
                            return idx >= 0 ? idx : 0
                        }
                        onActivated: (idx) => {
                            if (root.document && root.targetRow >= 0) {
                                root.document.cells.updatePlotField(root.targetRow, "style", styleIds[idx])
                                root.triggerAutoRenderNow()
                            }
                        }
                    }

                    Controls.Label {
                        text: i18n("Export style:")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.ComboBox {
                        id: exportStyleCombo
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        readonly property var styleIds: ["auto", "gnuplot", "breeze", "breeze_light", "breeze_dark"]
                        model: [
                            i18n("Follow Default (%1)", root.plotStyleDisplayName(AppSettings.defaultExportPlotStyle)),
                            i18n("Classic Gnuplot"),
                            i18n("System Theme"),
                            i18n("Light"),
                            i18n("Dark")
                        ]
                        currentIndex: {
                            const s = root.targetCell ? (root.targetCell.plotExportStyle || "auto") : "auto"
                            const idx = styleIds.indexOf(s)
                            return idx >= 0 ? idx : 0
                        }
                        onActivated: (idx) => {
                            if (root.document && root.targetRow >= 0) {
                                root.document.cells.updatePlotField(root.targetRow, "exportStyle", styleIds[idx])
                            }
                        }
                    }

                    Controls.Label {
                        text: i18n("Size:")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.CheckBox {
                        id: defaultSizeCheck
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: i18n("Use default (%1 × %2)", AppSettings.plotWidth, AppSettings.plotHeight)
                        font: Kirigami.Theme.smallFont
                        checked: root.usingDefaultSize
                        onToggled: {
                            if (!root.document || root.targetRow < 0) return
                            root.document.beginUndoMacro(i18n("Change Plot Size"))
                            if (checked) {
                                root.document.cells.updatePlotField(root.targetRow, "width", 0)
                                root.document.cells.updatePlotField(root.targetRow, "height", 0)
                            } else {
                                root.document.cells.updatePlotField(root.targetRow, "width", AppSettings.plotWidth)
                                root.document.cells.updatePlotField(root.targetRow, "height", AppSettings.plotHeight)
                            }
                            root.document.endUndoMacro()
                            root.triggerAutoRenderNow()
                        }
                    }

                    Controls.Label {
                        visible: !root.usingDefaultSize
                        text: i18n("Width (px):")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.SpinBox {
                        id: widthSpin
                        visible: !root.usingDefaultSize
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        from: 200
                        to: 3000
                        stepSize: 20
                        editable: true
                        value: root.effectivePlotWidth
                        onValueModified: {
                            if (root.document && root.targetRow >= 0) {
                                root.document.cells.updatePlotField(root.targetRow, "width", value)
                                root.scheduleAutoRender()
                            }
                        }
                    }

                    Controls.Label {
                        visible: !root.usingDefaultSize
                        text: i18n("Height (px):")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.SpinBox {
                        id: heightSpin
                        visible: !root.usingDefaultSize
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        from: 160
                        to: 2400
                        stepSize: 20
                        editable: true
                        value: root.effectivePlotHeight
                        onValueModified: {
                            if (root.document && root.targetRow >= 0) {
                                root.document.cells.updatePlotField(root.targetRow, "height", value)
                                root.scheduleAutoRender()
                            }
                        }
                    }
                }

                // Labels & Ranges (hidden in raw script mode)
                Kirigami.Separator {
                    Layout.fillWidth: true
                    visible: !root.isRawScriptMode
                }

                GridLayout {
                    Layout.fillWidth: true
                    visible: !root.isRawScriptMode
                    columns: 2
                    columnSpacing: Kirigami.Units.smallSpacing
                    rowSpacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        text: i18n("Title:")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.TextField {
                        id: titleField
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        placeholderText: i18n("Optional plot title")
                        onTextEdited: if (root.document && root.targetRow >= 0) {
                            root.document.cells.updatePlotField(root.targetRow, "title", text)
                            root.scheduleAutoRender()
                        }
                        onAccepted: root.applyAndRender()
                        Keys.onPressed: (event) => root.handleUndoRedoKey(event)
                    }

                    Controls.Label {
                        text: i18n("X Axis:")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.TextField {
                        id: xLabelField
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        placeholderText: i18n("X axis title")
                        onTextEdited: if (root.document && root.targetRow >= 0) {
                            root.document.cells.updatePlotField(root.targetRow, "xLabel", text)
                            root.scheduleAutoRender()
                        }
                        onAccepted: root.applyAndRender()
                        Keys.onPressed: (event) => root.handleUndoRedoKey(event)
                    }

                    Controls.Label {
                        text: i18n("Y Axis:")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.TextField {
                        id: yLabelField
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        placeholderText: i18n("Y axis title")
                        onTextEdited: if (root.document && root.targetRow >= 0) {
                            root.document.cells.updatePlotField(root.targetRow, "yLabel", text)
                            root.scheduleAutoRender()
                        }
                        onAccepted: root.applyAndRender()
                        Keys.onPressed: (event) => root.handleUndoRedoKey(event)
                    }

                    Controls.Label {
                        visible: root.is3DPlot
                        text: i18n("Z Axis:")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.TextField {
                        id: zLabelField
                        visible: root.is3DPlot
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        placeholderText: i18n("Z axis title")
                        onTextEdited: if (root.document && root.targetRow >= 0) {
                            root.document.cells.updatePlotField(root.targetRow, "zLabel", text)
                            root.scheduleAutoRender()
                        }
                        onAccepted: root.applyAndRender()
                        Keys.onPressed: (event) => root.handleUndoRedoKey(event)
                    }

                    // Parameter t Range for parametric / polar
                    Controls.Label {
                        visible: root.isParametricOrPolar
                        text: i18n("t Range:")
                        font: Kirigami.Theme.smallFont
                    }
                    RowLayout {
                        visible: root.isParametricOrPolar
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: Kirigami.Units.smallSpacing
                        Controls.TextField {
                            id: tMinField
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            onTextEdited: root.scheduleAutoRender()
                            onEditingFinished: if (root.targetCell
                                && root.commitRangeField("tMinExpr", "tMin", text, root.targetCell.plotTMinExpr, root.targetCell.plotTMin)) {
                                root.triggerAutoRenderNow()
                            }
                            onAccepted: root.applyAndRender()
                        }
                        Controls.Label { text: "…" }
                        Controls.TextField {
                            id: tMaxField
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            onTextEdited: root.scheduleAutoRender()
                            onEditingFinished: if (root.targetCell
                                && root.commitRangeField("tMaxExpr", "tMax", text, root.targetCell.plotTMaxExpr, root.targetCell.plotTMax)) {
                                root.triggerAutoRenderNow()
                            }
                            onAccepted: root.applyAndRender()
                        }
                    }

                    // X Range
                    Controls.Label {
                        visible: !root.isParametricOrPolar || (root.targetCell !== null && !root.targetCell.plotAutoY)
                        text: i18n("X Range:")
                        font: Kirigami.Theme.smallFont
                    }
                    RowLayout {
                        visible: !root.isParametricOrPolar || (root.targetCell !== null && !root.targetCell.plotAutoY)
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: Kirigami.Units.smallSpacing
                        Controls.TextField {
                            id: xMinField
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            onTextEdited: root.scheduleAutoRender()
                            onEditingFinished: if (root.targetCell
                                && root.commitRangeField("xMinExpr", "xMin", text, root.targetCell.plotXMinExpr, root.targetCell.plotXMin)) {
                                root.triggerAutoRenderNow()
                            }
                            onAccepted: root.applyAndRender()
                        }
                        Controls.Label { text: "…" }
                        Controls.TextField {
                            id: xMaxField
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            onTextEdited: root.scheduleAutoRender()
                            onEditingFinished: if (root.targetCell
                                && root.commitRangeField("xMaxExpr", "xMax", text, root.targetCell.plotXMaxExpr, root.targetCell.plotXMax)) {
                                root.triggerAutoRenderNow()
                            }
                            onAccepted: root.applyAndRender()
                        }
                    }

                    // Y Range & Auto Y
                    Controls.Label {
                        text: i18n("Y Range:")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.CheckBox {
                        id: autoYCheck
                        text: i18n("Auto Y")
                        font: Kirigami.Theme.smallFont
                        checked: root.targetCell ? Boolean(root.targetCell.plotAutoY) : true
                        onToggled: if (root.document && root.targetRow >= 0) {
                            root.document.cells.updatePlotField(root.targetRow, "autoY", checked)
                            root.triggerAutoRenderNow()
                        }
                    }

                    Item { visible: root.targetCell !== null && !root.targetCell.plotAutoY }
                    RowLayout {
                        visible: root.targetCell !== null && !root.targetCell.plotAutoY
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: Kirigami.Units.smallSpacing
                        Controls.TextField {
                            id: yMinField
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            onTextEdited: root.scheduleAutoRender()
                            onEditingFinished: if (root.targetCell
                                && root.commitRangeField("yMinExpr", "yMin", text, root.targetCell.plotYMinExpr, root.targetCell.plotYMin)) {
                                root.triggerAutoRenderNow()
                            }
                            onAccepted: root.applyAndRender()
                        }
                        Controls.Label { text: "…" }
                        Controls.TextField {
                            id: yMaxField
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            onTextEdited: root.scheduleAutoRender()
                            onEditingFinished: if (root.targetCell
                                && root.commitRangeField("yMaxExpr", "yMax", text, root.targetCell.plotYMaxExpr, root.targetCell.plotYMax)) {
                                root.triggerAutoRenderNow()
                            }
                            onAccepted: root.applyAndRender()
                        }
                    }

                    // Grid & Legend
                    Controls.Label {
                        text: i18n("Display:")
                        font: Kirigami.Theme.smallFont
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.mediumSpacing
                        Controls.CheckBox {
                            text: i18n("Grid")
                            font: Kirigami.Theme.smallFont
                            checked: root.targetCell ? Boolean(root.targetCell.plotShowGrid) : true
                            onToggled: if (root.document && root.targetRow >= 0) {
                                root.document.cells.updatePlotField(root.targetRow, "showGrid", checked)
                                root.triggerAutoRenderNow()
                            }
                        }
                        Controls.CheckBox {
                            text: i18n("Legend")
                            font: Kirigami.Theme.smallFont
                            checked: root.targetCell ? Boolean(root.targetCell.plotShowLegend) : true
                            onToggled: if (root.document && root.targetRow >= 0) {
                                root.document.cells.updatePlotField(root.targetRow, "showLegend", checked)
                                root.triggerAutoRenderNow()
                            }
                        }
                    }

                    // Samples (standalone structured Gnuplot cells)
                    Controls.Label {
                        visible: root.isPlotCell && !root.isBoundToMaxima
                        text: i18n("Samples:")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.SpinBox {
                        id: samplesSpin
                        visible: root.isPlotCell && !root.isBoundToMaxima
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        from: 30
                        to: 20000
                        stepSize: 100
                        editable: true
                        value: root.targetCell ? (root.targetCell.plotSamples || 1000) : 1000
                        onValueModified: if (root.document && root.targetRow >= 0) {
                            root.document.cells.updatePlotField(root.targetRow, "samples", value)
                            root.scheduleAutoRender()
                        }
                    }

                    // 3D View Angles
                    Controls.Label {
                        visible: root.is3DPlot
                        text: i18n("Elevation (X):")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.SpinBox {
                        id: rotXSpin
                        visible: root.is3DPlot
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        from: 0
                        to: 180
                        stepSize: 5
                        editable: true
                        value: (root.targetCell && root.targetCell.plotViewRotX !== undefined && root.targetCell.plotViewRotX !== null)
                               ? Math.round(root.targetCell.plotViewRotX) : 60
                        Controls.ToolTip.visible: hovered
                        Controls.ToolTip.text: i18n("Elevation angle (X rotation)")
                        onValueModified: if (root.document && root.targetRow >= 0) {
                            root.document.cells.updatePlotField(root.targetRow, "viewRotX", value)
                            root.scheduleAutoRender()
                        }
                    }

                    Controls.Label {
                        visible: root.is3DPlot
                        text: i18n("Azimuth (Z):")
                        font: Kirigami.Theme.smallFont
                    }
                    Controls.SpinBox {
                        id: rotZSpin
                        visible: root.is3DPlot
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        from: 0
                        to: 360
                        stepSize: 10
                        editable: true
                        value: (root.targetCell && root.targetCell.plotViewRotZ !== undefined && root.targetCell.plotViewRotZ !== null)
                               ? Math.round(root.targetCell.plotViewRotZ) : 30
                        Controls.ToolTip.visible: hovered
                        Controls.ToolTip.text: i18n("Azimuth angle (Z rotation)")
                        onValueModified: if (root.document && root.targetRow >= 0) {
                            root.document.cells.updatePlotField(root.targetRow, "viewRotZ", value)
                            root.scheduleAutoRender()
                        }
                    }
                }

                // Explicit Apply & Plot button (hidden when Auto-update is enabled)
                Controls.Button {
                    Layout.fillWidth: true
                    visible: !AppSettings.plotConfigAutoUpdate
                    icon.name: "media-playback-start"
                    text: i18n("Apply && Plot")
                    highlighted: true
                    enabled: AppSettings.gnuplotAvailable
                    onClicked: root.applyAndRender()
                }
            }

            // Collapsible Gnuplot Script viewer
            Controls.ToolButton {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                flat: true
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: root.scriptExpanded
                                       ? i18n("Collapse Gnuplot script")
                                       : i18n("Expand Gnuplot script")
                Accessible.name: i18n("Gnuplot Script")
                onClicked: root.scriptExpanded = !root.scriptExpanded

                contentItem: RowLayout {
                    spacing: Kirigami.Units.smallSpacing
                    Kirigami.Icon {
                        source: root.scriptExpanded ? "go-down" : "go-next"
                        implicitWidth: Kirigami.Units.iconSizes.small
                        implicitHeight: Kirigami.Units.iconSizes.small
                    }
                    Kirigami.Heading {
                        Layout.fillWidth: true
                        level: 5
                        text: i18n("Gnuplot Script")
                    }
                }
            }

            Controls.TextArea {
                Layout.fillWidth: true
                Layout.minimumHeight: Kirigami.Units.gridUnit * 6
                visible: root.scriptExpanded
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                text: {
                    if (!root.scriptExpanded || !root.targetCell) return ""
                    return root.targetCell.cellType === 1
                           ? (root.targetCell.plotGeneratedScript || root.targetCell.plotRawScript || "")
                           : (root.targetCell.capturedPlotGeneratedScript || root.targetCell.capturedPlotScript || "")
                }
                background: Rectangle {
                    color: Kirigami.Theme.alternateBackgroundColor
                    radius: Kirigami.Units.cornerRadius
                }
            }
        }
    }
}
