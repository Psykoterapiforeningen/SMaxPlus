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
    required property string cellInput
    required property int executionCount
    required property bool cellBusy
    required property string luaOutput
    required property bool luaHasValue
    required property var luaDiagnostics
    required property string errorMessage
    required property bool cellCollapsed
    required property string cellSummary
    required property string cellTitle
    property bool isActive: false

    // A cell is in a problem state when evaluation failed or when the source
    // does not parse. Kept in one place so the rail, the header icon and the
    // diagnostic block cannot disagree.
    readonly property bool hasProblem: errorMessage.length > 0 || luaDiagnostics.length > 0

    signal focusedEditorChanged(var editorItem)
    signal activated()

    function focusPrimaryEditor() {
        luaEditor.forceActiveFocus()
    }

    // Reads the notifying revision first: a plain invokable call inside a
    // binding would never re-evaluate, so file writes and deletes would not
    // update this button's visibility.
    function luaFileExists() {
        if (!card.document)
            return false
        const _revision = card.document.luaCellFilesRevision
        return card.document.luaCellFileExists(card.cellId)
    }

    showClickFeedback: false

    Connections {
        target: card
        function onCellInputChanged() {
            if (luaEditor.text !== card.cellInput) {
                const pos = Math.min(luaEditor.cursorPosition, card.cellInput.length)
                luaEditor.text = card.cellInput
                luaEditor.cursorPosition = pos
            }
        }
    }

    // Subtle Breeze left accent rail
    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 3
        radius: 1.5
        color: {
            if (card.hasProblem) return Kirigami.Theme.negativeTextColor
            if (card.cellBusy) return Kirigami.Theme.neutralTextColor
            if (card.isActive || luaEditor.activeFocus) return Kirigami.Theme.highlightColor
            return Kirigami.Theme.positiveTextColor
        }
        opacity: card.hasProblem || card.cellBusy
                 || card.isActive || luaEditor.activeFocus ? 1.0 : 0.25
    }

    Kirigami.PromptDialog {
        id: reloadConflictDialog
        title: i18n("Reload from file?")
        subtitle: i18n("This cell changed after its file was written. Reloading replaces the cell text; Undo can restore it.")
        dialogType: Kirigami.PromptDialog.Warning
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        modal: true
        onAccepted: card.document.reloadLuaCellFromFile(card.cellId, true)
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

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
                text: card.executionCount > 0 ? ("[L" + card.executionCount + "]") : "[  ]"
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.bold: true
                color: card.executionCount > 0 ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor
            }

            Controls.Label {
                text: i18n("Lua")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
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

            Kirigami.Icon {
                source: "data-error"
                visible: card.luaDiagnostics.length > 0
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
                color: Kirigami.Theme.negativeTextColor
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
                enabled: !card.cellBusy
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Evaluate cell (Shift+Enter)")
                onClicked: card.document.evaluateCell(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "document-open"
                display: Controls.AbstractButton.IconOnly
                // toString().trim() rather than trimmed(): an input injected as a
                // variant (tests, restored documents) is not a JS string, and a
                // throwing binding leaves "enabled" stuck at its old value.
                enabled: card.cellInput ? card.cellInput.toString().trim().length > 0 : false
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Open in external editor")
                onClicked: card.document.openLuaCellExternally(card.cellId)
            }

            Controls.ToolButton {
                icon.name: "view-refresh"
                display: Controls.AbstractButton.IconOnly
                visible: card.luaFileExists()
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Reload from file")
                onClicked: {
                    if (!card.document.reloadLuaCellFromFile(card.cellId)
                        && card.document.luaCellReloadConflict(card.cellId)) {
                        reloadConflictDialog.open()
                    }
                }
            }

            Controls.ToolButton {
                icon.name: "view-right-new"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Show owned symbols in Inspector")
                onClicked: Workspace.openCellInInspector(card.cellId)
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
                Controls.ToolTip.text: i18n("Insert Lua cell below")
                onClicked: card.document.addLuaCell(card.cellRow + 1)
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

        ColumnLayout {
            Layout.fillWidth: true
            visible: !card.cellCollapsed
            spacing: Kirigami.Units.smallSpacing

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Math.max(Kirigami.Units.gridUnit * 2.6,
                                         luaEditor.implicitHeight + Kirigami.Units.smallSpacing)
                radius: Kirigami.Units.cornerRadius
                color: Kirigami.Theme.alternateBackgroundColor
                border.width: luaEditor.activeFocus ? 2 : 1
                border.color: luaEditor.activeFocus ? Kirigami.Theme.highlightColor
                                                    : Kirigami.Theme.disabledTextColor

                Controls.TextArea {
                    id: luaEditor
                    Accessible.name: i18n("Lua cell input")
                    anchors.fill: parent
                    text: card.cellInput
                    placeholderText: i18n("Enter Lua code… (Shift+Enter evaluate · smax.get / smax.set share symbols)")
                    font.family: Kirigami.Theme.fixedWidthFont.family
                    font.pointSize: AppSettings.editorFontSize
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                    background: null
                    padding: Kirigami.Units.smallSpacing

                    onTextChanged: {
                        if (text !== card.cellInput && card.document) {
                            card.document.cells.updateInput(card.cellRow, text)
                        }
                    }

                    onActiveFocusChanged: {
                        if (activeFocus) {
                            card.activated()
                            Workspace.setInspectorCellId(card.cellId)
                            card.focusedEditorChanged(luaEditor)
                        }
                    }

                    Keys.onPressed: (event) => {
                        if (EditorFocus.move(luaEditor, event, false)) return
                        if (event.matches(StandardKey.Undo)) {
                            event.accepted = true
                            if (card.document && card.document.canUndo) {
                                card.document.undo()
                            }
                            return
                        }
                        if (event.matches(StandardKey.Redo)) {
                            event.accepted = true
                            if (card.document && card.document.canRedo) {
                                card.document.redo()
                            }
                            return
                        }
                        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                && (event.modifiers & Qt.ShiftModifier)) {
                            event.accepted = true
                            card.document.evaluateCell(card.cellRow)
                            return
                        }
                    }

                    SyntaxHighlighting.SyntaxHighlighter {
                        textEdit: luaEditor
                        definition: "Lua"
                    }
                }
            }

            // Syntax problems found before evaluation. Deliberately not an
            // InlineMessage: they are a property of the text, not an event, and
            // they must not push the evaluation error out of view.
            ColumnLayout {
                objectName: "luaSyntaxBox"
                Layout.fillWidth: true
                visible: card.luaDiagnostics.length > 0
                spacing: 2

                Controls.Label {
                    text: i18n("Problems")
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.negativeTextColor
                }

                Repeater {
                    model: card.luaDiagnostics.slice(0, 3)
                    Controls.Label {
                        required property var modelData
                        Layout.fillWidth: true
                        // The parser reports only a line; luacheck and the language
                        // server also report a column.
                        text: modelData.column > 0
                              ? i18n("Line %1, column %2: %3", modelData.line,
                                     modelData.column, modelData.message)
                              : i18n("Line %1: %2", modelData.line, modelData.message)
                        textFormat: Text.PlainText
                        font: Kirigami.Theme.smallFont
                        color: Kirigami.Theme.negativeTextColor
                        wrapMode: Text.WordWrap
                    }
                }
            }

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: card.errorMessage.length > 0
                type: Kirigami.MessageType.Error
                text: card.errorMessage
            }

            Rectangle {
                id: luaOutputBox
                objectName: "luaOutputBox"
                Layout.fillWidth: true
                visible: card.luaHasValue && card.luaOutput.length > 0
                implicitHeight: Math.max(Kirigami.Units.gridUnit * 2,
                                         luaOutputColumn.implicitHeight + Kirigami.Units.smallSpacing * 2)
                radius: Kirigami.Units.cornerRadius
                color: Kirigami.Theme.alternateBackgroundColor
                border.width: 1
                border.color: Kirigami.Theme.disabledTextColor

                ColumnLayout {
                    id: luaOutputColumn
                    objectName: "luaOutputColumn"
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    spacing: 2

                    RowLayout {
                        Layout.fillWidth: true
                        Controls.Label {
                            Layout.fillWidth: true
                            text: card.executionCount > 0 ? ("[L" + card.executionCount + "]") : "[out]"
                            font.family: Kirigami.Theme.fixedWidthFont.family
                            font.bold: true
                            color: Kirigami.Theme.positiveTextColor
                        }
                        Controls.ToolButton {
                            icon.name: "edit-copy"
                            text: i18n("Copy")
                            display: Controls.AbstractButton.TextBesideIcon
                            font: Kirigami.Theme.smallFont
                            Controls.ToolTip.visible: hovered
                            Controls.ToolTip.text: i18n("Copy Lua output to clipboard")
                            onClicked: Workspace.copyCellOutput(card.cellRow)
                        }
                    }

                    Controls.TextArea {
                        id: luaOutputArea
                        Layout.fillWidth: true
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.Wrap
                        text: card.luaOutput
                        font.family: Kirigami.Theme.fixedWidthFont.family
                        font.pointSize: AppSettings.editorFontSize
                        color: Kirigami.Theme.textColor
                        background: null
                        padding: 0
                    }
                }
            }
        }
    }
}
