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
    property bool outdated: false
    required property string cellInput
    required property int executionCount
    required property bool cellBusy
    required property string outputLatex
    required property string outputLinear
    required property string output2D
    required property string errorMessage
    required property string outputViewMode
    required property string capturedPlotScript
    required property string capturedPlotSvgPath
    required property string capturedPlotError
    required property int capturedPlotRevision
    required property string linkedPlotCellId
    required property int plotWidth
    required property int plotHeight
    required property string plotStyle
    required property bool plotCollapsed
    required property bool cellCollapsed
    required property string cellSummary
    required property string cellTitle
    property bool isActive: false
    property real stableCardWidth: 0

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

    signal focusedEditorChanged(var editorItem)
    signal requestExportPlot(int row, string format)
    signal jumpToCell(string targetCellId)

    function focusPrimaryEditor() {
        mathEditor.forceActiveFocus()
    }

    property var ghostData: ({ available: false })
    property bool ghostDismissed: false
    property var completionItems: []
    property var calltipData: ({ active: false })

    function sessionVars() {
        return card.document ? card.document.variables : []
    }

    function sessionFuncs() {
        return card.document ? card.document.functions : []
    }

    function sessionSyms() {
        return card.document ? card.document.sessionSymbols : []
    }

    function escapeHtml(s) {
        if (!s) return ""
        return String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }

    function formatCalltipSignature(ctx) {
        if (!ctx || !ctx.active) return ""
        const name = escapeHtml(ctx.name)
        const params = ctx.params || []
        const activeIdx = ctx.argIndex || 0
        if (params.length === 0) {
            return "<b>" + name + "()</b>"
        }
        const hl = Kirigami.Theme.highlightColor.toString()
        const parts = []
        for (let i = 0; i < params.length; ++i) {
            const p = escapeHtml(params[i])
            if (i === activeIdx || (activeIdx >= params.length && i === params.length - 1)) {
                parts.push("<b><span style='color:" + hl + "; text-decoration: underline;'>" + p + "</span></b>")
            } else {
                parts.push(p)
            }
        }
        return "<b>" + name + "</b>(" + parts.join(", ") + ")"
    }

    function kindBadgeText(kind) {
        if (kind === "function") return "fn"
        if (kind === "constant") return "const"
        if (kind === "variable") return "var"
        if (kind === "keyword") return "kw"
        return "sym"
    }

    function kindBadgeColor(kind, source) {
        if (source === "session") return Kirigami.Theme.positiveTextColor
        if (kind === "function") return Kirigami.Theme.highlightColor
        if (kind === "constant") return Kirigami.Theme.neutralTextColor
        return Kirigami.Theme.disabledTextColor
    }

    Timer {
        id: assistanceCoalesceTimer
        interval: 0
        repeat: false
        onTriggered: card.refreshEditorAssistanceNow()
    }

    function refreshEditorAssistance() {
        assistanceCoalesceTimer.restart()
    }

    function refreshEditorAssistanceNow() {
        if (!mathEditor.activeFocus) {
            card.ghostData = ({ available: false })
            card.calltipData = ({ active: false })
            return
        }

        if (AppSettings.parameterHintsEnabled) {
            card.calltipData = MaximaRef.calltipContext(
                mathEditor.text,
                mathEditor.cursorPosition,
                card.sessionFuncs()
            )
        } else {
            card.calltipData = ({ active: false })
        }

        if (AppSettings.inlineCompletionEnabled && !card.ghostDismissed && mathEditor.selectedText.length === 0) {
            card.ghostData = MaximaRef.ghostCompletion(
                mathEditor.text,
                mathEditor.cursorPosition,
                card.sessionVars(),
                card.sessionFuncs(),
                card.sessionSyms(),
                AppSettings.completionMinPrefixLength,
                AppSettings.completionInsertMode
            )
        } else {
            card.ghostData = ({ available: false })
        }

        if (completionPopup.visible) {
            card.refreshCompletionPopup(false)
        }
    }

    function activeInlineGhostSuffix() {
        if (completionPopup.visible) {
            const item = card.completionItems[completionList.currentIndex]
            return item && item.restOfLineEmpty === true ? (item.ghostSuffix || "") : ""
        }
        return card.ghostData.available && card.ghostData.restOfLineEmpty === true
                ? (card.ghostData.ghostSuffix || "") : ""
    }

    function refreshCompletionPopup(openIfFound) {
        const items = MaximaRef.completions(
            mathEditor.text,
            mathEditor.cursorPosition,
            card.sessionVars(),
            card.sessionFuncs(),
            card.sessionSyms(),
            AppSettings.completionInsertMode,
            30
        )
        card.completionItems = items
        if (items.length === 0) {
            completionPopup.close()
            return
        }
        completionList.currentIndex = 0
        if (openIfFound && !completionPopup.visible) {
            completionPopup.open()
        }
    }

    function acceptCompletion(payload) {
        if (!payload || !payload.replacementText) return
        const start = payload.replaceStart
        const end = payload.replaceEnd
        const replacement = payload.replacementText

        completionPopup.close()
        card.ghostData = ({ available: false })
        card.ghostDismissed = false

        mathEditor.remove(start, end)
        mathEditor.insert(start, replacement)

        if (payload.selectionStart >= 0 && payload.selectionLength > 0) {
            mathEditor.select(start + payload.selectionStart, start + payload.selectionStart + payload.selectionLength)
        } else {
            mathEditor.cursorPosition = start + payload.cursorOffset
        }
        mathEditor.forceActiveFocus()
        card.refreshEditorAssistance()
    }

    Connections {
        target: AppSettings
        function onEditorAssistanceChanged() {
            if (mathEditor.activeFocus) {
                card.refreshEditorAssistance()
            }
        }
    }

    Connections {
        target: MaximaRef
        function onIndexedSymbolsChanged() {
            if (mathEditor.activeFocus) {
                card.refreshEditorAssistance()
            }
        }
    }

    Connections {
        target: card
        function onCellInputChanged() {
            if (mathEditor.text !== card.cellInput) {
                const pos = Math.min(mathEditor.cursorPosition, card.cellInput.length)
                mathEditor.text = card.cellInput
                mathEditor.cursorPosition = pos
                card.refreshEditorAssistance()
            }
        }
    }

    showClickFeedback: false

    // Subtle Breeze left accent rail
    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 3
        radius: 1.5
        color: {
            if (card.errorMessage.length > 0) return Kirigami.Theme.negativeTextColor
            if (card.cellBusy) return Kirigami.Theme.neutralTextColor
            if (card.isActive || mathEditor.activeFocus) return Kirigami.Theme.highlightColor
            return "transparent"
        }
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        // Cell header bar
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

            Controls.Label {
                text: card.executionCount > 0 ? ("[%i" + card.executionCount + "]") : "[  ]"
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.bold: true
                color: card.executionCount > 0 ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor
            }

            Controls.Label {
                text: i18n("Maxima")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }

            Controls.Label {
                visible: card.outdated
                color: Kirigami.Theme.neutralTextColor
                font.bold: true
                text: i18n("Outdated")
                Controls.ToolTip.visible: staleHover.hovered
                Controls.ToolTip.text: i18n("Run this cell again to apply the new slider values.")
                HoverHandler { id: staleHover }
            }

            CellTitleEditor {
                document: card.document
                cellRow: card.cellRow
                cellTitle: card.cellTitle
                cellSummary: card.cellSummary
                cellCollapsed: card.cellCollapsed
                monospaceFallback: true
                onActivated: card.focusedEditorChanged(null)
            }

            Controls.BusyIndicator {
                visible: card.cellBusy
                running: card.cellBusy
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
            }

            Controls.ToolButton {
                icon.name: "media-playback-start"
                text: i18n("Evaluate")
                display: Controls.AbstractButton.TextBesideIcon
                enabled: !card.cellBusy && AppSettings.maximaAvailable
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Evaluate cell (Shift+Enter)")
                onClicked: card.document.evaluateCell(card.cellRow)
            }

            CellPageMoveButton {
                document: card.document
                cellId: card.cellId
            }

            CellDragHandle {
                document: card.document
                cellRow: card.cellRow
            }

            Controls.ToolButton {
                icon.name: "go-up"
                display: Controls.AbstractButton.IconOnly
                enabled: card.cellRow > 0
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Move cell up")
                onClicked: card.document.moveCellUp(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "go-down"
                display: Controls.AbstractButton.IconOnly
                enabled: card.document && card.cellRow + 1 < card.document.cells.count
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Move cell down")
                onClicked: card.document.moveCellDown(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "list-add"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Insert Math cell below")
                onClicked: card.document.addMathCell(card.cellRow + 1)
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

        // Collapsible Math cell body
        ColumnLayout {
            Layout.fillWidth: true
            visible: !card.cellCollapsed
            spacing: Kirigami.Units.smallSpacing

        // Syntax-highlighted Maxima input editor
        Rectangle {
            id: editorFrame
            Layout.fillWidth: true
            implicitHeight: Math.max(Kirigami.Units.gridUnit * 2.6, mathEditor.implicitHeight + Kirigami.Units.smallSpacing)
            radius: Kirigami.Units.cornerRadius
            color: Kirigami.Theme.alternateBackgroundColor
            border.width: mathEditor.activeFocus ? 2 : 1
            border.color: mathEditor.activeFocus ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor

            Controls.TextArea {
                id: mathEditor
                Accessible.name: i18n("Math cell input")
                anchors.fill: parent
                text: card.cellInput
                placeholderText: i18n("Enter Maxima expression… (Shift+Enter evaluate · Ctrl+Space complete · F1 docs)")
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: AppSettings.editorFontSize
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                background: null
                padding: Kirigami.Units.smallSpacing

                onTextChanged: {
                    card.ghostDismissed = false
                    if (text !== card.cellInput && card.document) {
                        card.document.cells.updateInput(card.cellRow, text)
                    }
                    card.refreshEditorAssistance()
                }

                onCursorPositionChanged: card.refreshEditorAssistance()
                onSelectedTextChanged: card.refreshEditorAssistance()

                onActiveFocusChanged: {
                    if (activeFocus) {
                        card.focusedEditorChanged(mathEditor)
                        card.refreshEditorAssistance()
                    } else {
                        assistanceCoalesceTimer.stop()
                        completionPopup.close()
                        card.ghostData = ({ available: false })
                        card.calltipData = ({ active: false })
                    }
                }

                Keys.onShortcutOverride: (event) => {
                    if (event.key === Qt.Key_Escape
                        && (completionPopup.visible || (card.ghostData && card.ghostData.available))) {
                        event.accepted = true
                    }
                }

                Keys.onPressed: (event) => {
                    if (EditorFocus.move(mathEditor, event, false)) return
                    if (event.matches(StandardKey.Undo)) {
                        event.accepted = true
                        completionPopup.close()
                        card.ghostData = ({ available: false })
                        if (card.document && card.document.canUndo) {
                            card.document.undo()
                        }
                        return
                    }
                    if (event.matches(StandardKey.Redo)) {
                        event.accepted = true
                        completionPopup.close()
                        card.ghostData = ({ available: false })
                        if (card.document && card.document.canRedo) {
                            card.document.redo()
                        }
                        return
                    }

                    // F1: Lookup highlighted dropdown item, symbol under cursor, or enclosing function
                    if (event.key === Qt.Key_F1) {
                        event.accepted = true
                        let sym = ""
                        if (completionPopup.visible && completionList.currentIndex >= 0 && completionList.currentIndex < card.completionItems.length) {
                            sym = card.completionItems[completionList.currentIndex].name
                            completionPopup.close()
                        } else {
                            sym = MaximaRef.symbolForHelpLookup(text, cursorPosition)
                        }
                        Workspace.openReference(sym, true)
                        return
                    }

                    // Ctrl+Space: Open full completion dropdown
                    if (event.key === Qt.Key_Space && (event.modifiers & Qt.ControlModifier)) {
                        event.accepted = true
                        card.ghostDismissed = false
                        card.refreshCompletionPopup(true)
                        return
                    }

                    // Shift+Enter: Evaluate cell (dismiss any completion UI first)
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                        && (event.modifiers & Qt.ShiftModifier)) {
                        event.accepted = true
                        completionPopup.close()
                        card.ghostData = ({ available: false })
                        card.document.evaluateCell(card.cellRow)
                        return
                    }

                    // Dropdown popup navigation & acceptance
                    if (completionPopup.visible) {
                        if (event.key === Qt.Key_Down) {
                            event.accepted = true
                            if (completionList.count > 0) {
                                completionList.currentIndex = (completionList.currentIndex + 1) % completionList.count
                            }
                            return
                        }
                        if (event.key === Qt.Key_Up) {
                            event.accepted = true
                            if (completionList.count > 0) {
                                completionList.currentIndex = (completionList.currentIndex - 1 + completionList.count) % completionList.count
                            }
                            return
                        }
                        if (event.key === Qt.Key_Tab || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            event.accepted = true
                            if (completionList.currentIndex >= 0 && completionList.currentIndex < card.completionItems.length) {
                                card.acceptCompletion(card.completionItems[completionList.currentIndex])
                            } else {
                                completionPopup.close()
                            }
                            return
                        }
                        if (event.key === Qt.Key_Escape) {
                            event.accepted = true
                            completionPopup.close()
                            return
                        }
                    }

                    // Inline ghost-text acceptance (Tab only) & dismissal (Esc)
                    if (card.ghostData && card.ghostData.available) {
                        if (event.key === Qt.Key_Tab && event.modifiers === Qt.NoModifier) {
                            event.accepted = true
                            card.acceptCompletion(card.ghostData)
                            return
                        }
                        if (event.key === Qt.Key_Escape) {
                            event.accepted = true
                            card.ghostDismissed = true
                            card.ghostData = ({ available: false })
                            return
                        }
                    }
                }

                SyntaxHighlighting.SyntaxHighlighter {
                    textEdit: mathEditor
                    definition: "Maxima"
                }

                // Inline ghost-text overlay when cursor is at end of line (stays visible even when Ctrl+Space popup is open)
                Text {
                    id: inlineGhostLabel
                    readonly property string suffixText: {
                        // Touch reactive dependencies so QML re-evaluates when popup selection changes
                        const _vis = completionPopup.visible
                        const _idx = completionList.currentIndex
                        const _items = card.completionItems
                        const _gd = card.ghostData
                        return card.activeInlineGhostSuffix()
                    }
                    visible: mathEditor.activeFocus && suffixText.length > 0
                    x: mathEditor.cursorRectangle.x
                    y: mathEditor.cursorRectangle.y
                    width: Math.max(0, mathEditor.width - mathEditor.cursorRectangle.x - mathEditor.rightPadding)
                    height: mathEditor.cursorRectangle.height
                    verticalAlignment: Text.AlignVCenter
                    text: suffixText
                    font.family: mathEditor.font.family
                    font.pointSize: mathEditor.font.pointSize
                    color: Kirigami.Theme.disabledTextColor
                    opacity: 0.65
                    elide: Text.ElideRight
                    clip: true
                    z: 2
                }
            }

            // Mid-line non-overlapping ghost pill (when trailing characters exist on the same line)
            Rectangle {
                id: midLineGhostPill
                visible: mathEditor.activeFocus
                         && !completionPopup.visible
                         && card.ghostData.available === true
                         && card.ghostData.restOfLineEmpty === false
                x: Math.min(mathEditor.cursorRectangle.x, Math.max(4, editorFrame.width - width - 4))
                y: mathEditor.cursorRectangle.y + mathEditor.cursorRectangle.height + 2
                width: midLineGhostRow.implicitWidth + Kirigami.Units.smallSpacing * 2
                height: midLineGhostRow.implicitHeight + 4
                radius: Kirigami.Units.cornerRadius
                color: Kirigami.Theme.backgroundColor
                border.width: 1
                border.color: Kirigami.Theme.highlightColor
                z: 10

                RowLayout {
                    id: midLineGhostRow
                    anchors.centerIn: parent
                    spacing: 4
                    Controls.Label {
                        text: "Tab ⇥"
                        font: Kirigami.Theme.smallFont
                        color: Kirigami.Theme.highlightColor
                    }
                    Controls.Label {
                        text: card.ghostData.available ? (card.ghostData.replacementText || "") : ""
                        font.family: Kirigami.Theme.fixedWidthFont.family
                        font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                        color: Kirigami.Theme.textColor
                    }
                }
            }

            // Ctrl+Space candidate dropdown popup (non-focus-stealing so typing continues smoothly)
            Controls.Popup {
                id: completionPopup
                parent: editorFrame
                readonly property Item overlayItem: Controls.Overlay.overlay
                readonly property real cursorTopInOverlay: {
                    if (!visible || !overlayItem)
                        return 0
                    return editorFrame.mapToItem(overlayItem, 0, mathEditor.cursorRectangle.y).y
                }
                readonly property real gap: 4
                readonly property real spaceAbove: Math.max(0, cursorTopInOverlay - gap)
                readonly property real spaceBelow: overlayItem
                                                   ? Math.max(0, overlayItem.height - cursorTopInOverlay
                                                                  - mathEditor.cursorRectangle.height - gap)
                                                   : Infinity

                x: Math.max(0, Math.min(mathEditor.cursorRectangle.x, editorFrame.width - width))
                y: spaceBelow < height && spaceAbove > spaceBelow
                   ? mathEditor.cursorRectangle.y - height - gap
                   : mathEditor.cursorRectangle.y + mathEditor.cursorRectangle.height + gap
                width: Math.min(editorFrame.width, Kirigami.Units.gridUnit * 32,
                                Math.max(Kirigami.Units.gridUnit * 22, editorFrame.width * 0.65))
                margins: 0
                padding: 4
                focus: false
                modal: false
                closePolicy: Controls.Popup.CloseOnPressOutside

                background: Rectangle {
                    color: Kirigami.Theme.backgroundColor
                    border.width: 1
                    border.color: Kirigami.Theme.highlightColor
                    radius: Kirigami.Units.cornerRadius
                }

                contentItem: ColumnLayout {
                    spacing: 4

                    ListView {
                        id: completionList
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(
                            Kirigami.Units.gridUnit * 11,
                            Math.max(Kirigami.Units.gridUnit * 2, contentHeight),
                            Math.max(0, Math.max(completionPopup.spaceAbove, completionPopup.spaceBelow)
                                        - completionPopup.topPadding - completionPopup.bottomPadding))
                        clip: true
                        model: card.completionItems
                        keyNavigationEnabled: false
                        highlightFollowsCurrentItem: true
                        highlightMoveDuration: 0

                        Controls.ScrollBar.vertical: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }

                        delegate: Controls.ItemDelegate {
                            id: compRow
                            required property var modelData
                            required property int index
                            width: completionList.width
                            highlighted: ListView.isCurrentItem
                            readonly property color kindColor: highlighted
                                                               ? Kirigami.Theme.highlightedTextColor
                                                               : card.kindBadgeColor(modelData.kind, modelData.source)
                            topPadding: 3
                            bottomPadding: 3
                            leftPadding: 6
                            rightPadding: 4
                            onClicked: card.acceptCompletion(modelData)

                            contentItem: RowLayout {
                                spacing: Kirigami.Units.smallSpacing

                                Rectangle {
                                    implicitWidth: kindLbl.implicitWidth + 8
                                    implicitHeight: kindLbl.implicitHeight + 2
                                    radius: 3
                                    color: Qt.rgba(
                                        compRow.kindColor.r,
                                        compRow.kindColor.g,
                                        compRow.kindColor.b,
                                        0.16
                                    )
                                    Controls.Label {
                                        id: kindLbl
                                        anchors.centerIn: parent
                                        text: card.kindBadgeText(compRow.modelData.kind)
                                        font.family: Kirigami.Theme.fixedWidthFont.family
                                        font.pointSize: Math.max(8, AppSettings.editorFontSize - 2)
                                        color: compRow.kindColor
                                    }
                                }

                                Controls.Label {
                                    text: compRow.modelData.signature || compRow.modelData.name
                                    font.family: Kirigami.Theme.fixedWidthFont.family
                                    font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                                    font.bold: compRow.highlighted
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                    color: compRow.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                                }

                                Controls.ToolButton {
                                    visible: compRow.highlighted || compRow.hovered
                                    implicitWidth: 22
                                    implicitHeight: 22
                                    padding: 0
                                    icon.name: "help-contents"
                                    icon.width: 14
                                    icon.height: 14
                                    display: Controls.AbstractButton.IconOnly
                                    flat: true
                                    Accessible.name: Controls.ToolTip.text
                                    Controls.ToolTip.visible: hovered || activeFocus
                                    Controls.ToolTip.text: i18n("Open in Reference (F1)")
                                    onClicked: {
                                        completionPopup.close()
                                        Workspace.openReference(compRow.modelData.name, true)
                                    }
                                }
                            }
                        }
                    }

                    Kirigami.Separator {
                        Layout.fillWidth: true
                        visible: completionList.currentIndex >= 0 && completionList.currentIndex < card.completionItems.length
                    }

                    // Selected candidate inline summary preview
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 4
                        Layout.rightMargin: 4
                        Layout.bottomMargin: 2
                        spacing: 2
                        visible: completionList.currentIndex >= 0 && completionList.currentIndex < card.completionItems.length

                        readonly property var currentItem: (completionList.currentIndex >= 0 && completionList.currentIndex < card.completionItems.length)
                                                           ? card.completionItems[completionList.currentIndex]
                                                           : null

                        Controls.Label {
                            Layout.fillWidth: true
                            text: parent.currentItem ? (parent.currentItem.summary || "") : ""
                            font: Kirigami.Theme.smallFont
                            color: Kirigami.Theme.textColor
                            wrapMode: Text.WordWrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                        }

                        Controls.Label {
                            Layout.fillWidth: true
                            text: i18n("Tab/Enter accept · F1 full reference · Esc close")
                            font.pointSize: Math.max(8, Kirigami.Theme.smallFont.pointSize - 1)
                            color: Kirigami.Theme.disabledTextColor
                        }
                    }
                }
            }
        }

        // Inline parameter signature calltip bar (when cursor is inside known function parentheses)
        Rectangle {
            Layout.fillWidth: true
            visible: card.calltipData && card.calltipData.active === true && mathEditor.activeFocus
            implicitHeight: calltipRow.implicitHeight + Kirigami.Units.smallSpacing
            radius: Kirigami.Units.cornerRadius
            color: Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.08)
            border.width: 1
            border.color: Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.35)

            RowLayout {
                id: calltipRow
                anchors.fill: parent
                anchors.leftMargin: Kirigami.Units.smallSpacing
                anchors.rightMargin: Kirigami.Units.smallSpacing
                spacing: Kirigami.Units.smallSpacing

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1

                    Controls.Label {
                        Layout.fillWidth: true
                        textFormat: Text.RichText
                        text: card.formatCalltipSignature(card.calltipData)
                        font.family: Kirigami.Theme.fixedWidthFont.family
                        font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                        wrapMode: Text.Wrap
                        color: Kirigami.Theme.textColor
                    }

                    Controls.Label {
                        Layout.fillWidth: true
                        visible: Boolean(card.calltipData && card.calltipData.summary && card.calltipData.summary.length > 0)
                        text: card.calltipData && card.calltipData.summary ? card.calltipData.summary : ""
                        font: Kirigami.Theme.smallFont
                        color: Kirigami.Theme.disabledTextColor
                        elide: Text.ElideRight
                    }
                }

                Controls.ToolButton {
                    icon.name: "help-contents"
                    text: i18n("Docs")
                    display: Controls.AbstractButton.TextBesideIcon
                    font: Kirigami.Theme.smallFont
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Open full reference entry (F1)")
                    onClicked: {
                        if (card.calltipData && card.calltipData.name) {
                            Workspace.openReference(card.calltipData.name, true)
                        }
                    }
                }
            }
        }

        // Maxima error banner
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: card.errorMessage.length > 0
            type: Kirigami.MessageType.Error
            text: card.errorMessage
        }

        // Evaluated output / export format region
        ColumnLayout {
            id: outputSection
            readonly property bool hasResult: card.outputLatex.length > 0 || card.outputLinear.length > 0 || card.output2D.length > 0
            Layout.fillWidth: true
            visible: hasResult || card.outputViewMode === "maxima" || card.cellInput.trim().length > 0
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Separator { Layout.fillWidth: true }

            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Controls.Label {
                    text: card.executionCount > 0
                          ? ("[%o" + card.executionCount + "]")
                          : (outputSection.hasResult ? "[out]" : i18n("Format:"))
                    font.family: outputSection.hasResult ? Kirigami.Theme.fixedWidthFont.family : Kirigami.Theme.smallFont.family
                    font.bold: outputSection.hasResult
                    color: outputSection.hasResult ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.disabledTextColor
                }

                Controls.ButtonGroup { id: viewModeGroup }

                Controls.ToolButton {
                    Controls.ButtonGroup.group: viewModeGroup
                    checkable: true
                    checked: card.outputViewMode === "math2d"
                    text: i18n("2D Math")
                    font: Kirigami.Theme.smallFont
                    onClicked: card.document.cells.updateOutputViewMode(card.cellRow, "math2d")
                }
                Controls.ToolButton {
                    Controls.ButtonGroup.group: viewModeGroup
                    checkable: true
                    checked: card.outputViewMode === "unicode2d"
                    text: i18n("2D Text")
                    font: Kirigami.Theme.smallFont
                    onClicked: card.document.cells.updateOutputViewMode(card.cellRow, "unicode2d")
                }
                Controls.ToolButton {
                    Controls.ButtonGroup.group: viewModeGroup
                    checkable: true
                    checked: card.outputViewMode === "linear"
                    text: i18n("Linear")
                    font: Kirigami.Theme.smallFont
                    onClicked: card.document.cells.updateOutputViewMode(card.cellRow, "linear")
                }
                Controls.ToolButton {
                    Controls.ButtonGroup.group: viewModeGroup
                    checkable: true
                    checked: card.outputViewMode === "latex"
                    text: i18n("LaTeX")
                    font: Kirigami.Theme.smallFont
                    onClicked: card.document.cells.updateOutputViewMode(card.cellRow, "latex")
                }
                Controls.ToolButton {
                    Controls.ButtonGroup.group: viewModeGroup
                    checkable: true
                    checked: card.outputViewMode === "maxima"
                    text: i18n("Maxima")
                    font: Kirigami.Theme.smallFont
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Show and export plain Maxima code")
                    onClicked: card.document.cells.updateOutputViewMode(card.cellRow, "maxima")
                }

                Item { Layout.fillWidth: true }

                Controls.ToolButton {
                    visible: outputSection.hasResult || (card.outputViewMode === "maxima" && card.cellInput.trim().length > 0)
                    icon.name: "edit-copy"
                    text: i18n("Copy")
                    display: Controls.AbstractButton.TextBesideIcon
                    font: Kirigami.Theme.smallFont
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: {
                        if (card.outputViewMode === "maxima") return i18n("Copy Maxima code to clipboard")
                        if (card.outputViewMode === "latex") return i18n("Copy LaTeX to clipboard")
                        if (card.outputViewMode === "linear") return i18n("Copy linear result to clipboard")
                        if (card.outputViewMode === "unicode2d") return i18n("Copy 2D text result to clipboard")
                        return i18n("Copy rendered 2D math image to clipboard")
                    }
                    onClicked: Workspace.copyCellOutput(card.cellRow)
                }
            }

            // 2D Native Qt Math Renderer (Breeze themed)
            Flickable {
                id: mathFormulaFlick
                Layout.fillWidth: true
                visible: outputSection.hasResult && card.outputViewMode === "math2d" && card.outputLatex.length > 0
                implicitHeight: Math.min(Kirigami.Units.gridUnit * 18, formulaItem.implicitHeight + Kirigami.Units.smallSpacing)
                contentWidth: formulaItem.implicitWidth
                contentHeight: formulaItem.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                MathFormulaItem {
                    id: formulaItem
                    x: mathFormulaFlick.contentX
                    y: mathFormulaFlick.contentY
                    latex: visible ? card.outputLatex : ""
                    textColor: Kirigami.Theme.textColor
                    accentColor: Kirigami.Theme.highlightColor
                    fontSize: Math.max(15, AppSettings.editorFontSize * 1.65)
                    width: Math.min(implicitWidth, mathFormulaFlick.width > 0 ? mathFormulaFlick.width : Kirigami.Units.gridUnit * 58)
                    height: Math.min(implicitHeight, mathFormulaFlick.height > 0 ? mathFormulaFlick.height : Kirigami.Units.gridUnit * 18)
                    viewportX: mathFormulaFlick.contentX
                    viewportY: mathFormulaFlick.contentY
                }

                Controls.ScrollBar.horizontal: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
                Controls.ScrollBar.vertical: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
            }

            // Automatic fallback note + Maxima 2D Unicode pretty-print when needed or selected
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: outputSection.hasResult && card.outputViewMode === "math2d" && formulaItem.fallbackRecommended && card.output2D.length > 0
                type: Kirigami.MessageType.Information
                text: i18n("Showing 2D text output alongside rendered math because this expression uses unsupported formatting.")
            }

            Flickable {
                Layout.fillWidth: true
                visible: outputSection.hasResult
                         && (card.outputViewMode === "unicode2d"
                             || (card.outputViewMode === "math2d" && (formulaItem.fallbackRecommended || card.outputLatex.length === 0)))
                implicitHeight: Math.min(Kirigami.Units.gridUnit * 16, unicodeLabel.implicitHeight + Kirigami.Units.smallSpacing * 2)
                contentWidth: unicodeLabel.implicitWidth + Kirigami.Units.smallSpacing * 2
                contentHeight: unicodeLabel.implicitHeight + Kirigami.Units.smallSpacing * 2
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                Controls.TextArea {
                    id: unicodeLabel
                    readOnly: true
                    selectByMouse: true
                    text: visible ? (card.output2D.length > 0 ? card.output2D : card.outputLinear) : ""
                    font.family: Kirigami.Theme.fixedWidthFont.family
                    font.pointSize: AppSettings.editorFontSize
                    color: Kirigami.Theme.textColor
                    background: null
                    padding: Kirigami.Units.smallSpacing
                }

                Controls.ScrollBar.horizontal: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
                Controls.ScrollBar.vertical: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
            }

            // Linear, raw LaTeX, or plain Maxima code preview
            Controls.TextArea {
                Layout.fillWidth: true
                visible: (outputSection.hasResult && (card.outputViewMode === "linear" || card.outputViewMode === "latex"))
                         || card.outputViewMode === "maxima"
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                text: {
                    if (!visible) return ""
                    if (card.outputViewMode === "maxima") return card.cellInput
                    return card.outputViewMode === "linear" ? card.outputLinear : card.outputLatex
                }
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: AppSettings.editorFontSize
                color: Kirigami.Theme.textColor
                background: Rectangle {
                    color: Kirigami.Theme.alternateBackgroundColor
                    radius: Kirigami.Units.cornerRadius
                }
            }
        }

        // Captured inline Maxima plot2d / plot3d output via Gnuplot
        ColumnLayout {
            Layout.fillWidth: true
            visible: card.capturedPlotScript.length > 0
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Separator { Layout.fillWidth: true }

            // Compact badge when extracted into a bound Plot cell below
            Rectangle {
                Layout.fillWidth: true
                visible: card.linkedPlotCellId.length > 0
                implicitHeight: linkedRow.implicitHeight + Kirigami.Units.smallSpacing * 2
                radius: Kirigami.Units.cornerRadius
                color: Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.08)
                border.width: 1
                border.color: Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.35)

                RowLayout {
                    id: linkedRow
                    anchors.fill: parent
                    anchors.leftMargin: Kirigami.Units.smallSpacing
                    anchors.rightMargin: Kirigami.Units.smallSpacing
                    spacing: Kirigami.Units.smallSpacing

                    Kirigami.Icon {
                        source: "office-chart-line"
                        implicitWidth: Kirigami.Units.iconSizes.small
                        implicitHeight: Kirigami.Units.iconSizes.small
                    }
                    Controls.Label {
                        Layout.fillWidth: true
                        text: i18n("Plot extracted to linked Gnuplot cell below")
                        font: Kirigami.Theme.smallFont
                        color: Kirigami.Theme.textColor
                        elide: Text.ElideRight
                    }
                    Controls.ToolButton {
                        icon.name: "go-down"
                        text: i18n("Focus Plot Cell")
                        display: Controls.AbstractButton.TextBesideIcon
                        font: Kirigami.Theme.smallFont
                        onClicked: {
                            Workspace.openCellInInspector(card.linkedPlotCellId)
                            card.jumpToCell(card.linkedPlotCellId)
                        }
                    }
                }
            }

            // Inline captured plot header & preview (hidden once extracted to a bound Plot cell)
            PlotToolbar {
                id: capturedPlotActions
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                visible: card.linkedPlotCellId.length === 0
                leadingContent: Component {
                    Flow {
                        spacing: capturedPlotActions.groupSpacing

                        Controls.ToolButton {
                            id: capturedPlotCollapse
                            height: capturedPlotActions.controlHeight
                            icon.name: card.plotCollapsed ? "go-next" : "go-down"
                            display: Controls.AbstractButton.IconOnly
                            Accessible.name: Controls.ToolTip.text
                            Controls.ToolTip.visible: hovered || activeFocus
                            Controls.ToolTip.text: card.plotCollapsed ? i18n("Expand plot") : i18n("Collapse plot")
                            onClicked: card.document.cells.updatePlotField(card.cellRow, "collapsed", !card.plotCollapsed)
                        }
                        Item {
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: Kirigami.Units.iconSizes.small
                            width: implicitWidth
                            height: capturedPlotActions.controlHeight

                            Kirigami.Icon {
                                anchors.centerIn: parent
                                source: "office-chart-line"
                                implicitWidth: Kirigami.Units.iconSizes.small
                                implicitHeight: Kirigami.Units.iconSizes.small
                            }
                        }
                        Controls.Label {
                            height: capturedPlotActions.controlHeight
                            width: Math.max(0, capturedPlotActions.leadingAvailableWidth
                                            - capturedPlotCollapse.implicitWidth
                                            - Kirigami.Units.iconSizes.small
                                            - capturedPlotActions.groupSpacing * 2)
                            elide: Text.ElideRight
                            text: i18n("Captured Maxima Plot (Gnuplot)")
                            font: Kirigami.Theme.smallFont
                            color: Kirigami.Theme.disabledTextColor
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }
                trailingContent: Component {
                    Flow {
                        spacing: capturedPlotActions.groupSpacing

                        Controls.ToolButton {
                            height: capturedPlotActions.controlHeight
                            icon.name: "window-duplicate"
                            text: i18n("Extract to Plot Cell")
                            display: Controls.AbstractButton.TextBesideIcon
                            font: Kirigami.Theme.smallFont
                            Controls.ToolTip.visible: hovered
                            Controls.ToolTip.text: i18n("Extract into a Gnuplot cell below, linked to this Maxima evaluation")
                            onClicked: {
                                const newId = card.document.extractMaximaPlotToCell(card.cellRow)
                                if (newId.length > 0) {
                                    Workspace.openCellInInspector(newId)
                                    card.jumpToCell(newId)
                                }
                            }
                        }
                        Controls.ToolButton {
                            height: capturedPlotActions.controlHeight
                            icon.name: "view-right-new"
                            text: i18n("Open in Inspector")
                            display: Controls.AbstractButton.TextBesideIcon
                            font: Kirigami.Theme.smallFont
                            onClicked: Workspace.openCellInInspector(card.cellId)
                        }
                        Controls.ToolButton {
                            height: capturedPlotActions.controlHeight
                            icon.name: "document-export"
                            text: i18n("SVG")
                            display: Controls.AbstractButton.TextBesideIcon
                            font: Kirigami.Theme.smallFont
                            enabled: AppSettings.gnuplotAvailable
                            onClicked: card.requestExportPlot(card.cellRow, "svg")
                        }
                        Controls.ToolButton {
                            height: capturedPlotActions.controlHeight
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

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: card.linkedPlotCellId.length === 0 && !card.plotCollapsed && card.capturedPlotError.length > 0
                type: Kirigami.MessageType.Warning
                text: card.capturedPlotError
            }

            Rectangle {
                Layout.fillWidth: true
                visible: card.linkedPlotCellId.length === 0 && !card.plotCollapsed && card.capturedPlotSvgPath.length > 0
                // Derive height from stableCardWidth (independent of the page scrollbar)
                // so scrollbar toggling cannot trigger a height-oscillation loop.
                implicitHeight: Math.max(
                    Kirigami.Units.gridUnit * 10,
                    Math.min(
                        Kirigami.Units.gridUnit * 32,
                        Math.round((card.stableCardWidth > 0 ? Math.max(1, card.stableCardWidth - Kirigami.Units.largeSpacing * 2) : (width > 0 ? width : 640)) * (card.effectivePlotHeight / Math.max(1, card.effectivePlotWidth)))
                    )
                )
                radius: Kirigami.Units.cornerRadius
                color: card.plotCanvasColor
                border.width: 1
                border.color: Kirigami.Theme.disabledTextColor

                Image {
                    id: capturedPlotImage
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    fillMode: Image.PreserveAspectFit
                    cache: true
                    asynchronous: true
                    smooth: true
                    readonly property int desiredSourceWidth: Math.max(card.effectivePlotWidth, Math.round(width * Screen.devicePixelRatio))
                    property int debouncedSourceWidth: card.effectivePlotWidth
                    onDesiredSourceWidthChanged: capturedPlotResizeTimer.restart()
                    Timer {
                        id: capturedPlotResizeTimer
                        interval: 120
                        repeat: false
                        onTriggered: capturedPlotImage.debouncedSourceWidth = capturedPlotImage.desiredSourceWidth
                    }
                    PlotTraceOverlay {
                        document: card.document
                        cellId: card.cellId
                        revision: card.capturedPlotRevision
                    }

                    sourceSize.width: debouncedSourceWidth
                    source: visible && card.capturedPlotSvgPath.length > 0
                            ? ((card.capturedPlotSvgPath.startsWith("/") ? "file://" : "file:///") + card.capturedPlotSvgPath + "?v=" + card.capturedPlotRevision)
                            : ""
                }
            }
        }
        }
    }
}
