import QtQuick
import QtQuick.Controls as Controls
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

    signal requestExportPlot(int row, string format)
    signal selectCell(int row)

    clip: true
    contentWidth: -1
    Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff

    readonly property int targetRow: {
        void(refreshTick)
        if (!document) return -1
        if (cellId.length > 0) {
            const idx = document.cells.count > 0 ? Workspace.inspectorCellRow : -1
            if (idx >= 0) return idx
        }
        const n = document.cells.count
        let fallbackMathRow = -1
        for (let i = 0; i < n; ++i) {
            const m = document.cells.getCellMap(i)
            if (m.cellType === 1) {
                return i
            }
            if (m.capturedPlotScript && m.capturedPlotScript.length > 0) {
                if (!m.linkedPlotCellId || m.linkedPlotCellId.length === 0) {
                    return i
                }
                if (fallbackMathRow < 0) {
                    fallbackMathRow = i
                }
            }
        }
        return fallbackMathRow
    }

    readonly property var targetCell: {
        void(refreshTick)
        if (!document || targetRow < 0) return null
        return document.cells.getCellMap(targetRow)
    }

    readonly property bool isPlotCell: targetCell !== null && targetCell.cellType === 1
    readonly property bool isCapturedMaximaPlot: targetCell !== null && targetCell.cellType === 0
                                                 && Boolean(targetCell.capturedPlotScript && targetCell.capturedPlotScript.length > 0)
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

    function syncFieldsFromModel(forceAll) {
        const c = root.targetCell
        if (!c) {
            lastSyncedCellId = ""
            return
        }
        const cellChanged = forceAll || (lastSyncedCellId !== c.cellId)
        lastSyncedCellId = c.cellId

        if (cellChanged || !titleField.activeFocus) titleField.text = c.plotTitle || ""
        if (cellChanged || !xLabelField.activeFocus) xLabelField.text = c.plotXLabel || ""
        if (cellChanged || !yLabelField.activeFocus) yLabelField.text = c.plotYLabel || ""
        if (cellChanged || !zLabelField.activeFocus) zLabelField.text = c.plotZLabel || ""
        if (cellChanged || !xMinField.activeFocus) xMinField.text = formatRangeNumber(c.plotXMin)
        if (cellChanged || !xMaxField.activeFocus) xMaxField.text = formatRangeNumber(c.plotXMax)
        if (cellChanged || !yMinField.activeFocus) yMinField.text = formatRangeNumber(c.plotYMin)
        if (cellChanged || !yMaxField.activeFocus) yMaxField.text = formatRangeNumber(c.plotYMax)
        if (cellChanged || !tMinField.activeFocus) tMinField.text = formatRangeNumber(c.plotTMin)
        if (cellChanged || !tMaxField.activeFocus) tMaxField.text = formatRangeNumber(c.plotTMax)
    }

    function commitFieldIfChanged(fieldName, newVal, currentVal) {
        if (!root.document || root.targetRow < 0) return
        if (newVal !== currentVal) {
            root.document.cells.updatePlotField(root.targetRow, fieldName, newVal)
        }
    }

    function commitNumericField(fieldName, textVal, currentVal) {
        const parsed = parseFloat(textVal)
        if (!isNaN(parsed) && Math.abs(parsed - Number(currentVal)) > 1e-9) {
            root.document.cells.updatePlotField(root.targetRow, fieldName, parsed)
        }
    }

    function applyAndRender() {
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
                commitNumericField("tMin", tMinField.text, c.plotTMin)
                commitNumericField("tMax", tMaxField.text, c.plotTMax)
            }
            if (!root.isParametricOrPolar || !c.plotAutoY) {
                commitNumericField("xMin", xMinField.text, c.plotXMin)
                commitNumericField("xMax", xMaxField.text, c.plotXMax)
            }
            if (!c.plotAutoY) {
                commitNumericField("yMin", yMinField.text, c.plotYMin)
                commitNumericField("yMax", yMaxField.text, c.plotYMax)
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

        root.document.renderPlotCell(root.targetRow)
    }

    function scheduleAutoRender() {
        if (AppSettings.plotConfigAutoUpdate) {
            autoRenderTimer.restart()
        }
    }

    function triggerAutoRenderNow() {
        if (AppSettings.plotConfigAutoUpdate) {
            autoRenderTimer.stop()
            applyAndRender()
        }
    }

    Timer {
        id: autoRenderTimer
        interval: 350
        repeat: false
        onTriggered: root.applyAndRender()
    }

    onTargetRowChanged: autoRenderTimer.stop()
    onDocumentChanged: autoRenderTimer.stop()
    onTargetCellChanged: syncFieldsFromModel(false)
    Component.onCompleted: syncFieldsFromModel(true)

    Connections {
        target: root.document
        function onUndoRedoPerformed() {
            autoRenderTimer.stop()
            root.syncFieldsFromModel(true)
        }
        function onPlotUpdated() { root.refreshTick++ }
        function onDirtyChanged() { root.refreshTick++ }
    }

    Connections {
        target: root.document ? root.document.cells : null
        function onDataChanged() { root.refreshTick++ }
        function onCountChanged() { root.refreshTick++ }
    }

    ColumnLayout {
        width: root.availableWidth
        spacing: Kirigami.Units.mediumSpacing

        Kirigami.PlaceholderMessage {
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.gridUnit * 3
            visible: root.targetCell === null
            icon.name: "office-chart-line"
            text: i18n("No Plot Selected")
            explanation: i18n("Add a Gnuplot cell or run plot2d/plot3d in a Math cell to inspect and configure it here.")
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

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            visible: root.targetCell !== null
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
                    Controls.ToolTip.visible: hovered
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
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    visible: parent.svgPath.length > 0
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    smooth: true
                    sourceSize.width: Math.max(root.effectivePlotWidth, Math.round(width * Screen.devicePixelRatio))
                    source: parent.svgPath.length > 0
                            ? ((parent.svgPath.startsWith("/") ? "file://" : "file:///") + parent.svgPath + "?v=" + parent.svgRev)
                            : ""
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

            // Interactive zoom / pan / reset controls
            RowLayout {
                Layout.fillWidth: true
                visible: root.targetCell !== null && !root.isRawScriptMode
                spacing: Kirigami.Units.smallSpacing

                Controls.Button {
                    icon.name: "zoom-in"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Zoom in")
                    onClicked: root.document.zoomPlotCell(root.targetRow, 0.7)
                }
                Controls.Button {
                    icon.name: "zoom-out"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Zoom out")
                    onClicked: root.document.zoomPlotCell(root.targetRow, 1.4)
                }
                Controls.Button {
                    icon.name: "go-previous"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Pan left")
                    onClicked: root.document.panPlotCell(root.targetRow, -0.2, 0.0)
                }
                Controls.Button {
                    icon.name: "go-next"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Pan right")
                    onClicked: root.document.panPlotCell(root.targetRow, 0.2, 0.0)
                }
                Controls.Button {
                    icon.name: "zoom-original"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Reset view")
                    onClicked: root.document.resetPlotView(root.targetRow)
                }
            }

            // 3D view rotation buttons
            RowLayout {
                Layout.fillWidth: true
                visible: root.targetCell !== null && !root.isRawScriptMode && root.is3DPlot
                spacing: Kirigami.Units.smallSpacing

                Controls.Label { text: i18n("3D View:") }
                Controls.Button { text: "←"; onClicked: root.document.rotatePlot3D(root.targetRow, 0, -15) }
                Controls.Button { text: "→"; onClicked: root.document.rotatePlot3D(root.targetRow, 0, 15) }
                Controls.Button { text: "↑"; onClicked: root.document.rotatePlot3D(root.targetRow, -10, 0) }
                Controls.Button { text: "↓"; onClicked: root.document.rotatePlot3D(root.targetRow, 10, 0) }
            }

            // Collapsible Plot Configuration header + Auto-update toggle
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                spacing: Kirigami.Units.smallSpacing

                Controls.ToolButton {
                    Layout.fillWidth: true
                    flat: true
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
                            level: 5
                            text: i18n("Plot Configuration")
                        }
                    }
                }

                Controls.CheckBox {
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
                            onEditingFinished: if (root.targetCell) {
                                root.commitNumericField("tMin", text, root.targetCell.plotTMin)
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
                            onEditingFinished: if (root.targetCell) {
                                root.commitNumericField("tMax", text, root.targetCell.plotTMax)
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
                            onEditingFinished: if (root.targetCell) {
                                root.commitNumericField("xMin", text, root.targetCell.plotXMin)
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
                            onEditingFinished: if (root.targetCell) {
                                root.commitNumericField("xMax", text, root.targetCell.plotXMax)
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
                            onEditingFinished: if (root.targetCell) {
                                root.commitNumericField("yMin", text, root.targetCell.plotYMin)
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
                            onEditingFinished: if (root.targetCell) {
                                root.commitNumericField("yMax", text, root.targetCell.plotYMax)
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
                        to: 5000
                        stepSize: 50
                        editable: true
                        value: root.targetCell ? (root.targetCell.plotSamples || 400) : 400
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
                        value: root.targetCell ? Math.round(root.targetCell.plotViewRotX || 60) : 60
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
                        value: root.targetCell ? Math.round(root.targetCell.plotViewRotZ || 30) : 30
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
                    text: i18n("Apply & Plot")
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
