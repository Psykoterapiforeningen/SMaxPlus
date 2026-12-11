import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.syntaxhighlighting as SyntaxHighlighting
import dk.insanitysmp.smaxplus 1.0
import "EditorFocus.js" as EditorFocus

Kirigami.AbstractCard {
    id: card

    required property NotebookDocument document
    required property int cellRow
    required property string cellId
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
    required property int plotRevision
    required property bool plotCollapsed
    required property bool cellCollapsed
    required property string cellSummary
    required property string boundMathCellId
    required property bool boundAutoUpdate
    required property string boundPlotScript
    property bool isActive: false
    property bool showGeneratedScript: false
    property real stableCardWidth: 0

    readonly property bool isBoundToMaxima: card.boundMathCellId.length > 0
    readonly property string effectivePlotStyle: (card.plotStyle === "auto" || card.plotStyle.length === 0)
                                                 ? AppSettings.defaultPlotStyle
                                                 : card.plotStyle
    readonly property color plotCanvasColor: {
        if (effectivePlotStyle === "breeze_light") return "#fcfcfc"
        if (effectivePlotStyle === "breeze_dark") return "#232629"
        if (effectivePlotStyle === "breeze") return Kirigami.Theme.backgroundColor
        return "#ffffff"
    }
    readonly property int effectivePlotWidth: card.plotWidth > 0 ? card.plotWidth : AppSettings.plotWidth
    readonly property int effectivePlotHeight: card.plotHeight > 0 ? card.plotHeight : AppSettings.plotHeight

    signal activated()
    signal requestExportPlot(int row, string format)
    signal jumpToCell(string targetCellId)

    function focusPrimaryEditor() {
        if (card.plotMode === "script") {
            rawScriptEditor.forceActiveFocus()
        } else {
            exprField.forceActiveFocus()
        }
    }

    readonly property var modeIds: ["plot2d", "plot3d", "parametric", "polar", "script"]
    readonly property var modeLabels: [
        i18n("2D Function y = f(x)"),
        i18n("3D Surface z = f(x, y)"),
        i18n("Parametric (x(t), y(t))"),
        i18n("Polar r = f(t)"),
        i18n("Raw Gnuplot Script")
    ]

    showClickFeedback: false

    function handleUndoRedoKey(event) {
        if (event.matches(StandardKey.Undo)) {
            event.accepted = true
            if (card.document && card.document.canUndo) {
                card.document.undo()
            }
            return true
        }
        if (event.matches(StandardKey.Redo)) {
            event.accepted = true
            if (card.document && card.document.canRedo) {
                card.document.redo()
            }
            return true
        }
        return false
    }

    function rangeDisplayText(expr, numVal) {
        return (expr && expr.length > 0) ? expr : numVal.toFixed(2)
    }

    function commitRangeField(fieldControl, exprFieldName, numFieldName, currentExpr, currentNum) {
        const trimmed = fieldControl.text.trim()
        if (trimmed.length === 0) {
            fieldControl.text = rangeDisplayText(currentExpr, currentNum)
            return
        }
        if (/^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/.test(trimmed)) {
            const v = parseFloat(trimmed)
            if (!isNaN(v) && isFinite(v)) {
                if ((currentExpr && currentExpr.length > 0) || Math.abs(v - currentNum) > 1e-9) {
                    card.document.cells.updatePlotField(card.cellRow, numFieldName, v)
                }
                fieldControl.text = v.toFixed(2)
                return
            }
        }
        if (trimmed !== (currentExpr || "")) {
            card.document.cells.updatePlotField(card.cellRow, exprFieldName, trimmed)
        }
        fieldControl.text = trimmed
    }

    function syncRangeFields() {
        const isParam = (card.plotMode === "parametric" || card.plotMode === "polar")
        const minText = isParam
                        ? rangeDisplayText(card.plotTMinExpr, card.plotTMin)
                        : rangeDisplayText(card.plotXMinExpr, card.plotXMin)
        const maxText = isParam
                        ? rangeDisplayText(card.plotTMaxExpr, card.plotTMax)
                        : rangeDisplayText(card.plotXMaxExpr, card.plotXMax)
        if (!xOrTMinField.activeFocus && xOrTMinField.text !== minText) xOrTMinField.text = minText
        if (!xOrTMaxField.activeFocus && xOrTMaxField.text !== maxText) xOrTMaxField.text = maxText
        const yMinText = rangeDisplayText(card.plotYMinExpr, card.plotYMin)
        const yMaxText = rangeDisplayText(card.plotYMaxExpr, card.plotYMax)
        if (!yMinField.activeFocus && yMinField.text !== yMinText) yMinField.text = yMinText
        if (!yMaxField.activeFocus && yMaxField.text !== yMaxText) yMaxField.text = yMaxText
    }

    Connections {
        target: card
        function onPlotExpressionsChanged() {
            if (exprField.text !== card.plotExpressions) {
                const pos = Math.min(exprField.cursorPosition, card.plotExpressions.length)
                exprField.text = card.plotExpressions
                exprField.cursorPosition = pos
            }
        }
        function onPlotTitleChanged() {
            if (titleField.text !== card.plotTitle) {
                const pos = Math.min(titleField.cursorPosition, card.plotTitle.length)
                titleField.text = card.plotTitle
                titleField.cursorPosition = pos
            }
        }
        function onPlotRawScriptChanged() {
            if (rawScriptEditor.text !== card.plotRawScript) {
                const pos = Math.min(rawScriptEditor.cursorPosition, card.plotRawScript.length)
                rawScriptEditor.text = card.plotRawScript
                rawScriptEditor.cursorPosition = pos
            }
        }
        function onPlotModeChanged() { card.syncRangeFields() }
        function onPlotXMinChanged() { card.syncRangeFields() }
        function onPlotXMaxChanged() { card.syncRangeFields() }
        function onPlotTMinChanged() { card.syncRangeFields() }
        function onPlotTMaxChanged() { card.syncRangeFields() }
        function onPlotYMinChanged() { card.syncRangeFields() }
        function onPlotYMaxChanged() { card.syncRangeFields() }
        function onPlotXMinExprChanged() { card.syncRangeFields() }
        function onPlotXMaxExprChanged() { card.syncRangeFields() }
        function onPlotTMinExprChanged() { card.syncRangeFields() }
        function onPlotTMaxExprChanged() { card.syncRangeFields() }
        function onPlotYMinExprChanged() { card.syncRangeFields() }
        function onPlotYMaxExprChanged() { card.syncRangeFields() }
    }

    Connections {
        target: card.document
        function onUndoRedoPerformed() {
            card.syncRangeFields()
        }
    }

    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 3
        radius: 1.5
        color: card.plotError.length > 0
               ? Kirigami.Theme.negativeTextColor
               : (card.isActive ? Kirigami.Theme.highlightColor : Kirigami.Theme.positiveTextColor)
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        // Header toolbar
        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Controls.ToolButton {
                icon.name: card.cellCollapsed ? "go-next" : "go-down"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: card.cellCollapsed ? i18n("Expand cell") : i18n("Collapse cell")
                onClicked: card.document.cells.setCollapsed(card.cellRow, !card.cellCollapsed)
            }

            Kirigami.Icon {
                source: "office-chart-line"
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
            }

            Controls.Label {
                text: i18n("Gnuplot")
                font.bold: true
                color: Kirigami.Theme.highlightColor
            }

            Controls.ComboBox {
                id: modeCombo
                visible: !card.cellCollapsed
                model: card.modeLabels
                enabled: !card.isBoundToMaxima
                currentIndex: Math.max(0, card.modeIds.indexOf(card.plotMode))
                onActivated: (idx) => {
                    card.activated()
                    card.document.cells.updatePlotField(card.cellRow, "mode", card.modeIds[idx])
                }
            }

            Controls.Label {
                visible: card.cellCollapsed
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: Kirigami.Theme.disabledTextColor
                text: card.cellSummary
            }

            Controls.BusyIndicator {
                visible: card.plotBusy
                running: card.plotBusy
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
            }

            Item { Layout.fillWidth: true; visible: !card.cellCollapsed }

            Controls.ToolButton {
                icon.name: "media-playback-start"
                text: i18n("Plot")
                display: Controls.AbstractButton.TextBesideIcon
                onClicked: {
                    card.activated()
                    card.document.renderPlotCell(card.cellRow)
                }
            }

            Controls.ToolButton {
                icon.name: "view-right-new"
                text: i18n("Inspector")
                display: Controls.AbstractButton.TextBesideIcon
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Open in Inspector")
                onClicked: {
                    card.activated()
                    Workspace.openCellInInspector(card.cellId)
                }
            }

            CellDragHandle {
                document: card.document
                cellRow: card.cellRow
            }

            Controls.ToolButton {
                icon.name: "go-up"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Move cell up")
                enabled: card.cellRow > 0
                onClicked: card.document.moveCellUp(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "go-down"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Move cell down")
                enabled: card.document && card.cellRow + 1 < card.document.cells.count
                onClicked: card.document.moveCellDown(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "edit-delete"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Delete cell")
                onClicked: card.document.removeCell(card.cellRow)
            }
        }

        // Collapsible plot cell body
        ColumnLayout {
            Layout.fillWidth: true
            visible: !card.cellCollapsed
            spacing: Kirigami.Units.smallSpacing

        // Maxima-bound status bar (Focus Math Cell + auto-update toggle + Make Independent button)
        Rectangle {
            Layout.fillWidth: true
            visible: card.isBoundToMaxima
            implicitHeight: boundBannerRow.implicitHeight + Kirigami.Units.smallSpacing * 2
            radius: Kirigami.Units.cornerRadius
            color: Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.08)
            border.width: 1
            border.color: Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.35)

            PlotToolbar {
                id: boundBannerRow
                anchors.top: parent.top
                anchors.topMargin: Kirigami.Units.smallSpacing
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: Kirigami.Units.smallSpacing
                anchors.rightMargin: Kirigami.Units.smallSpacing
                height: implicitHeight
                leadingContent: Component {
                    Flow {
                        spacing: boundBannerRow.groupSpacing

                        Item {
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: Kirigami.Units.iconSizes.small
                            width: implicitWidth
                            height: boundBannerRow.controlHeight

                            Kirigami.Icon {
                                anchors.centerIn: parent
                                implicitWidth: Kirigami.Units.iconSizes.small
                                implicitHeight: Kirigami.Units.iconSizes.small
                                source: "link"
                            }
                        }
                        Controls.Label {
                            height: boundBannerRow.controlHeight
                            width: Math.max(0, boundBannerRow.leadingAvailableWidth
                                            - Kirigami.Units.iconSizes.small
                                            - boundBannerRow.groupSpacing)
                            text: i18n("Bound to Maxima evaluation")
                            font: Kirigami.Theme.smallFont
                            color: Kirigami.Theme.textColor
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
                trailingContent: Component {
                    Flow {
                        spacing: boundBannerRow.groupSpacing

                        Controls.ToolButton {
                            height: boundBannerRow.controlHeight
                            icon.name: "go-up"
                            text: i18n("Focus Math Cell")
                            display: Controls.AbstractButton.TextBesideIcon
                            font: Kirigami.Theme.smallFont
                            onClicked: card.jumpToCell(card.boundMathCellId)
                        }
                        Controls.CheckBox {
                            height: boundBannerRow.controlHeight
                            rightPadding: padding + Kirigami.Units.smallSpacing
                            text: i18n("Auto-update")
                            font: Kirigami.Theme.smallFont
                            checked: card.boundAutoUpdate
                            Controls.ToolTip.visible: hovered
                            Controls.ToolTip.text: i18n("Automatically update this plot whenever the linked Maxima cell is re-evaluated")
                            onToggled: card.document.cells.updatePlotField(card.cellRow, "boundAutoUpdate", checked)
                        }
                        Controls.Button {
                            height: boundBannerRow.controlHeight
                            icon.name: "unlock"
                            text: i18n("Make Independent")
                            font: Kirigami.Theme.smallFont
                            Controls.ToolTip.visible: hovered
                            Controls.ToolTip.text: i18n("Detach from the Maxima cell and unlock Expressions for standalone Gnuplot editing")
                            onClicked: {
                                card.activated()
                                card.document.unbindPlotCell(card.cellRow)
                            }
                        }
                    }
                }
            }
        }

        // Structured plot controls (hidden in raw script mode unless bound to Maxima)
        GridLayout {
            Layout.fillWidth: true
            visible: card.plotMode !== "script" || card.isBoundToMaxima
            columns: 4
            columnSpacing: Kirigami.Units.smallSpacing
            rowSpacing: Kirigami.Units.smallSpacing

            Controls.Label {
                text: card.plotMode === "parametric" ? i18n("x(t), y(t):") : i18n("Expressions:")
                opacity: card.isBoundToMaxima ? 0.65 : 1.0
            }
            Controls.TextField {
                id: exprField
                Layout.fillWidth: true
                Layout.columnSpan: 3
                enabled: !card.isBoundToMaxima
                text: card.plotExpressions
                font.family: Kirigami.Theme.fixedWidthFont.family
                placeholderText: card.isBoundToMaxima
                                 ? i18n("Driven by linked Maxima evaluation (click Make Independent to edit)")
                                 : (card.plotMode === "plot3d"
                                    ? "sin(sqrt(x^2+y^2))/sqrt(x^2+y^2)"
                                    : (card.plotMode === "parametric" ? "cos(t), sin(t)" : "sin(x), cos(x)"))
                Controls.ToolTip.visible: hovered && !card.isBoundToMaxima
                Controls.ToolTip.text: i18n("Use ${expr} to insert Maxima variables, functions, or expressions (for example: ${a}*sin(x) or ${f(x)})")
                onActiveFocusChanged: if (activeFocus) card.activated()
                onTextEdited: card.document.cells.updatePlotField(card.cellRow, "expressions", text)
                onAccepted: card.document.renderPlotCell(card.cellRow)
                Keys.onPressed: (event) => card.handleUndoRedoKey(event)
            }

            Controls.Label { text: i18n("Title:") }
            Controls.TextField {
                id: titleField
                Layout.fillWidth: true
                text: card.plotTitle
                placeholderText: i18n("Optional plot title")
                onActiveFocusChanged: if (activeFocus) card.activated()
                onTextEdited: card.document.cells.updatePlotField(card.cellRow, "title", text)
                onAccepted: card.document.renderPlotCell(card.cellRow)
                Keys.onPressed: (event) => card.handleUndoRedoKey(event)
            }

            Controls.Label { text: card.plotMode === "parametric" || card.plotMode === "polar" ? i18n("t Range:") : i18n("X Range:") }
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                Controls.TextField {
                    id: xOrTMinField
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 5
                    text: (card.plotMode === "parametric" || card.plotMode === "polar")
                          ? card.rangeDisplayText(card.plotTMinExpr, card.plotTMin)
                          : card.rangeDisplayText(card.plotXMinExpr, card.plotXMin)
                    onActiveFocusChanged: if (activeFocus) card.activated()
                    onEditingFinished: {
                        const isParam = (card.plotMode === "parametric" || card.plotMode === "polar")
                        if (card.isBoundToMaxima) {
                            const currentVal = isParam ? card.plotTMin : card.plotXMin
                            const v = parseFloat(text)
                            if (!isNaN(v)) {
                                const field = isParam ? "tMin" : "xMin"
                                if (Math.abs(v - currentVal) > 1e-9) {
                                    card.document.cells.updatePlotField(card.cellRow, field, v)
                                }
                                text = v.toFixed(2)
                            } else {
                                text = currentVal.toFixed(2)
                            }
                            return
                        }
                        card.commitRangeField(xOrTMinField,
                                              isParam ? "tMinExpr" : "xMinExpr",
                                              isParam ? "tMin" : "xMin",
                                              isParam ? card.plotTMinExpr : card.plotXMinExpr,
                                              isParam ? card.plotTMin : card.plotXMin)
                    }
                    onAccepted: {
                        editingFinished()
                        card.document.renderPlotCell(card.cellRow)
                    }
                    Keys.onPressed: (event) => card.handleUndoRedoKey(event)
                }
                Controls.Label { text: "…" }
                Controls.TextField {
                    id: xOrTMaxField
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 5
                    text: (card.plotMode === "parametric" || card.plotMode === "polar")
                          ? card.rangeDisplayText(card.plotTMaxExpr, card.plotTMax)
                          : card.rangeDisplayText(card.plotXMaxExpr, card.plotXMax)
                    onActiveFocusChanged: if (activeFocus) card.activated()
                    onEditingFinished: {
                        const isParam = (card.plotMode === "parametric" || card.plotMode === "polar")
                        if (card.isBoundToMaxima) {
                            const currentVal = isParam ? card.plotTMax : card.plotXMax
                            const v = parseFloat(text)
                            if (!isNaN(v)) {
                                const field = isParam ? "tMax" : "xMax"
                                if (Math.abs(v - currentVal) > 1e-9) {
                                    card.document.cells.updatePlotField(card.cellRow, field, v)
                                }
                                text = v.toFixed(2)
                            } else {
                                text = currentVal.toFixed(2)
                            }
                            return
                        }
                        card.commitRangeField(xOrTMaxField,
                                              isParam ? "tMaxExpr" : "xMaxExpr",
                                              isParam ? "tMax" : "xMax",
                                              isParam ? card.plotTMaxExpr : card.plotXMaxExpr,
                                              isParam ? card.plotTMax : card.plotXMax)
                    }
                    onAccepted: {
                        editingFinished()
                        card.document.renderPlotCell(card.cellRow)
                    }
                    Keys.onPressed: (event) => card.handleUndoRedoKey(event)
                }
            }

            Controls.CheckBox {
                text: i18n("Grid")
                checked: card.plotShowGrid
                onToggled: {
                    card.document.cells.updatePlotField(card.cellRow, "showGrid", checked)
                    card.document.renderPlotCell(card.cellRow)
                }
            }

            Controls.CheckBox {
                text: i18n("Legend")
                checked: card.plotShowLegend
                onToggled: {
                    card.document.cells.updatePlotField(card.cellRow, "showLegend", checked)
                    card.document.renderPlotCell(card.cellRow)
                }
            }

            Controls.CheckBox {
                text: i18n("Auto Y")
                checked: card.plotAutoY
                onToggled: {
                    card.document.cells.updatePlotField(card.cellRow, "autoY", checked)
                    card.document.renderPlotCell(card.cellRow)
                }
            }

            RowLayout {
                visible: !card.plotAutoY
                spacing: Kirigami.Units.smallSpacing
                Controls.TextField {
                    id: yMinField
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 4.5
                    text: card.rangeDisplayText(card.plotYMinExpr, card.plotYMin)
                    onActiveFocusChanged: if (activeFocus) card.activated()
                    onEditingFinished: {
                        if (card.isBoundToMaxima) {
                            const v = parseFloat(text)
                            if (!isNaN(v)) {
                                if (Math.abs(v - card.plotYMin) > 1e-9) {
                                    card.document.cells.updatePlotField(card.cellRow, "yMin", v)
                                }
                                text = v.toFixed(2)
                            } else {
                                text = card.plotYMin.toFixed(2)
                            }
                            return
                        }
                        card.commitRangeField(yMinField, "yMinExpr", "yMin", card.plotYMinExpr, card.plotYMin)
                    }
                    onAccepted: {
                        editingFinished()
                        card.document.renderPlotCell(card.cellRow)
                    }
                    Keys.onPressed: (event) => card.handleUndoRedoKey(event)
                }
                Controls.Label { text: "…" }
                Controls.TextField {
                    id: yMaxField
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 4.5
                    text: card.rangeDisplayText(card.plotYMaxExpr, card.plotYMax)
                    onActiveFocusChanged: if (activeFocus) card.activated()
                    onEditingFinished: {
                        if (card.isBoundToMaxima) {
                            const v = parseFloat(text)
                            if (!isNaN(v)) {
                                if (Math.abs(v - card.plotYMax) > 1e-9) {
                                    card.document.cells.updatePlotField(card.cellRow, "yMax", v)
                                }
                                text = v.toFixed(2)
                            } else {
                                text = card.plotYMax.toFixed(2)
                            }
                            return
                        }
                        card.commitRangeField(yMaxField, "yMaxExpr", "yMax", card.plotYMaxExpr, card.plotYMax)
                    }
                    onAccepted: {
                        editingFinished()
                        card.document.renderPlotCell(card.cellRow)
                    }
                    Keys.onPressed: (event) => card.handleUndoRedoKey(event)
                }
            }
        }

        // Raw Gnuplot script editor
        Rectangle {
            Layout.fillWidth: true
            visible: card.plotMode === "script" && !card.isBoundToMaxima
            implicitHeight: Math.max(Kirigami.Units.gridUnit * 6, rawScriptEditor.implicitHeight + Kirigami.Units.smallSpacing)
            radius: Kirigami.Units.cornerRadius
            color: Kirigami.Theme.alternateBackgroundColor
            border.width: rawScriptEditor.activeFocus ? 2 : 1
            border.color: rawScriptEditor.activeFocus ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor

            Controls.TextArea {
                id: rawScriptEditor
                Accessible.name: i18n("Gnuplot script editor")
                anchors.fill: parent
                text: card.plotRawScript
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: AppSettings.editorFontSize
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                background: null
                padding: Kirigami.Units.smallSpacing

                onActiveFocusChanged: if (activeFocus) card.activated()
                onTextChanged: {
                    if (text !== card.plotRawScript && card.document) {
                        card.document.cells.updatePlotField(card.cellRow, "rawScript", text)
                    }
                }

                Keys.onPressed: (event) => {
                    if (EditorFocus.move(rawScriptEditor, event, false)) return
                    if (card.handleUndoRedoKey(event)) return
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                        && (event.modifiers & Qt.ShiftModifier)) {
                        event.accepted = true
                        card.document.renderPlotCell(card.cellRow)
                    }
                }

                SyntaxHighlighting.SyntaxHighlighter {
                    textEdit: rawScriptEditor
                    definition: "Gnuplot"
                }
            }
        }

        // Interactive zoom/pan/rotate + export toolbar
        PlotToolbar {
            id: plotActions
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            leadingContent: Component {
                Flow {
                    spacing: plotActions.groupSpacing

                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: card.plotCollapsed ? "go-next" : "go-down"
                        display: Controls.AbstractButton.IconOnly
                        Accessible.name: Controls.ToolTip.text
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: card.plotCollapsed ? i18n("Expand plot") : i18n("Collapse plot")
                        onClicked: card.document.cells.updatePlotField(card.cellRow, "collapsed", !card.plotCollapsed)
                    }
                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "zoom-in"
                        enabled: card.plotMode !== "script"
                        Accessible.name: Controls.ToolTip.text
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: i18n("Zoom in")
                        onClicked: card.document.zoomPlotCell(card.cellRow, 0.7)
                    }
                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "zoom-out"
                        enabled: card.plotMode !== "script"
                        Accessible.name: Controls.ToolTip.text
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: i18n("Zoom out")
                        onClicked: card.document.zoomPlotCell(card.cellRow, 1.4)
                    }
                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "go-previous"
                        enabled: card.plotMode !== "script"
                        Accessible.name: Controls.ToolTip.text
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: i18n("Pan left")
                        onClicked: card.document.panPlotCell(card.cellRow, -0.2, 0.0)
                    }
                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "go-next"
                        enabled: card.plotMode !== "script"
                        Accessible.name: Controls.ToolTip.text
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: i18n("Pan right")
                        onClicked: card.document.panPlotCell(card.cellRow, 0.2, 0.0)
                    }
                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "object-rotate-left"
                        visible: card.plotMode === "plot3d"
                        Accessible.name: Controls.ToolTip.text
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: i18n("Rotate 3D view left")
                        onClicked: card.document.rotatePlot3D(card.cellRow, 0, -15)
                    }
                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "object-rotate-right"
                        visible: card.plotMode === "plot3d"
                        Accessible.name: Controls.ToolTip.text
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: i18n("Rotate 3D view right")
                        onClicked: card.document.rotatePlot3D(card.cellRow, 0, 15)
                    }
                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "zoom-original"
                        enabled: card.plotMode !== "script"
                        Accessible.name: Controls.ToolTip.text
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: i18n("Reset plot view")
                        onClicked: card.document.resetPlotView(card.cellRow)
                    }
                }
            }
            trailingContent: Component {
                Flow {
                    spacing: plotActions.groupSpacing

                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "code-context"
                        checkable: true
                        checked: card.showGeneratedScript
                        text: i18n("Script")
                        display: Controls.AbstractButton.TextBesideIcon
                        font: Kirigami.Theme.smallFont
                        onClicked: card.showGeneratedScript = !card.showGeneratedScript
                    }
                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "document-export"
                        text: i18n("SVG")
                        display: Controls.AbstractButton.TextBesideIcon
                        font: Kirigami.Theme.smallFont
                        enabled: AppSettings.gnuplotAvailable
                        onClicked: card.requestExportPlot(card.cellRow, "svg")
                    }
                    Controls.ToolButton {
                        height: plotActions.controlHeight
                        icon.name: "image-x-generic"
                        text: i18n("PNG")
                        display: Controls.AbstractButton.TextBesideIcon
                        font: Kirigami.Theme.smallFont
                        enabled: AppSettings.gnuplotAvailable
                        onClicked: card.requestExportPlot(card.cellRow, "png")
                    }
                }
            }
        }

        // Error message (e.g. gnuplot missing or syntax issue)
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: card.plotError.length > 0
            type: Kirigami.MessageType.Warning
            text: card.plotError
        }

        // Rendered Gnuplot SVG Canvas (separately collapsible via plotCollapsed)
        Rectangle {
            Layout.fillWidth: true
            visible: !card.plotCollapsed && card.plotSvgPath.length > 0
            // Derive height from stableCardWidth (independent of the page scrollbar)
            // so scrollbar toggling cannot trigger a height-oscillation loop.
            implicitHeight: Math.max(
                Kirigami.Units.gridUnit * 10,
                Math.min(
                    Kirigami.Units.gridUnit * 34,
                    Math.round((card.stableCardWidth > 0 ? Math.max(1, card.stableCardWidth - Kirigami.Units.largeSpacing * 2) : (width > 0 ? width : 640)) * (card.effectivePlotHeight / Math.max(1, card.effectivePlotWidth)))
                )
            )
            radius: Kirigami.Units.cornerRadius
            color: card.plotCanvasColor
            border.width: 1
            border.color: Kirigami.Theme.disabledTextColor

            Image {
                id: plotSvgImage
                anchors.fill: parent
                anchors.margins: Kirigami.Units.smallSpacing
                fillMode: Image.PreserveAspectFit
                cache: true
                asynchronous: true
                smooth: true
                readonly property int desiredSourceWidth: Math.max(card.effectivePlotWidth, Math.round(width * Screen.devicePixelRatio))
                property int debouncedSourceWidth: card.effectivePlotWidth
                onDesiredSourceWidthChanged: plotSvgResizeTimer.restart()
                Timer {
                    id: plotSvgResizeTimer
                    interval: 120
                    repeat: false
                    onTriggered: plotSvgImage.debouncedSourceWidth = plotSvgImage.desiredSourceWidth
                }
                sourceSize.width: debouncedSourceWidth
                source: card.plotSvgPath.length > 0
                        ? ((card.plotSvgPath.startsWith("/") ? "file://" : "file:///") + card.plotSvgPath + "?v=" + card.plotRevision)
                        : ""
            }
        }

        // Placeholder before first render
        Rectangle {
            Layout.fillWidth: true
            visible: !card.plotCollapsed && card.plotSvgPath.length === 0 && card.plotError.length === 0
            implicitHeight: Kirigami.Units.gridUnit * 6
            radius: Kirigami.Units.cornerRadius
            color: Kirigami.Theme.alternateBackgroundColor
            border.width: 1
            border.color: Kirigami.Theme.disabledTextColor

            RowLayout {
                anchors.centerIn: parent
                spacing: Kirigami.Units.mediumSpacing
                Kirigami.Icon {
                    source: "office-chart-line"
                    implicitWidth: Kirigami.Units.iconSizes.medium
                    implicitHeight: Kirigami.Units.iconSizes.medium
                    color: Kirigami.Theme.disabledTextColor
                }
                Controls.Label {
                    text: i18n("Click Plot to render this Gnuplot chart")
                    color: Kirigami.Theme.disabledTextColor
                }
            }
        }

        // Generated Gnuplot script preview (also helpful when gnuplot isn't installed yet)
        Controls.TextArea {
            Layout.fillWidth: true
            visible: card.showGeneratedScript && card.plotGeneratedScript.length > 0
            readOnly: true
            selectByMouse: true
            text: card.plotGeneratedScript
            font.family: Kirigami.Theme.fixedWidthFont.family
            font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
            wrapMode: TextEdit.Wrap
            background: Rectangle {
                color: Kirigami.Theme.alternateBackgroundColor
                radius: Kirigami.Units.cornerRadius
            }
        }
        }
    }
}
