import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

CellCardFrame {
    id: card

    required property string cellInput
    required property int executionCount
    required property bool cellBusy
    required property string luaOutput
    required property bool luaHasValue
    required property var luaDiagnostics
    required property string errorMessage
    property bool isActive: false

    // A cell is in a problem state when evaluation failed or when the source
    // does not parse. Kept in one place so the rail, the header icon and the
    // diagnostic block cannot disagree.
    readonly property bool hasProblem: errorMessage.length > 0 || luaDiagnostics.length > 0

    signal focusedEditorChanged(var editorItem)
    signal activated()

    function focusPrimaryEditor() {
        luaEditorBox.editor.forceActiveFocus()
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

    monospaceFallback: true
    railColor: {
        if (card.hasProblem) return Kirigami.Theme.negativeTextColor
        if (card.cellBusy) return Kirigami.Theme.neutralTextColor
        if (card.isActive || luaEditorBox.editorActiveFocus) return Kirigami.Theme.highlightColor
        return Kirigami.Theme.positiveTextColor
    }
    railOpacity: card.hasProblem || card.cellBusy
                 || card.isActive || luaEditorBox.editorActiveFocus ? 1.0 : 0.25
    onTitleActivated: card.focusedEditorChanged(null)

    headerLeading: [
        Controls.Label {
            text: card.executionCount > 0 ? ("[L" + card.executionCount + "]") : "[  ]"
            font.family: Kirigami.Theme.fixedWidthFont.family
            font.bold: true
            color: card.executionCount > 0 ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor
        },
        Controls.Label {
            text: i18n("Lua")
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.disabledTextColor
        }
    ]

    headerTrailing: [
        Kirigami.Icon {
            source: "data-error"
            visible: card.luaDiagnostics.length > 0
            implicitWidth: Kirigami.Units.iconSizes.small
            implicitHeight: Kirigami.Units.iconSizes.small
            color: Kirigami.Theme.negativeTextColor
        },
        Controls.BusyIndicator {
            visible: card.cellBusy
            running: card.cellBusy
            implicitWidth: Kirigami.Units.iconSizes.small
            implicitHeight: Kirigami.Units.iconSizes.small
        },
        Controls.ToolButton {
            icon.name: "media-playback-start"
            text: i18n("Evaluate")
            display: Controls.AbstractButton.TextBesideIcon
            enabled: !card.cellBusy
            Controls.ToolTip.visible: hovered
            Controls.ToolTip.text: i18n("Evaluate cell (Shift+Enter)")
            onClicked: card.document.evaluateCell(card.cellRow)
        },
        IconToolButton {
            icon.name: "document-open"
            // toString().trim() rather than trimmed(): an input injected as a
            // variant (tests, restored documents) is not a JS string, and a
            // throwing binding leaves "enabled" stuck at its old value.
            enabled: card.cellInput ? card.cellInput.toString().trim().length > 0 : false
            tooltipText: i18n("Open in external editor")
            onClicked: card.document.openLuaCellExternally(card.cellId)
        },
        IconToolButton {
            icon.name: "view-refresh"
            visible: card.luaFileExists()
            tooltipText: i18n("Reload from file")
            onClicked: {
                if (!card.document.reloadLuaCellFromFile(card.cellId)
                    && card.document.luaCellReloadConflict(card.cellId)) {
                    reloadConflictDialog.open()
                }
            }
        },
        IconToolButton {
            icon.name: "view-right-new"
            tooltipText: i18n("Show owned symbols in Inspector")
            onClicked: Workspace.openCellInInspector(card.cellId)
        },
        IconToolButton {
            icon.name: "list-add"
            tooltipText: i18n("Insert Lua cell below")
            onClicked: card.document.addLuaCell(card.cellRow + 1)
        }
    ]

    Connections {
        target: card
        function onCellInputChanged() {
            luaEditorBox.syncFromModel(card.cellInput)
        }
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

    ColumnLayout {
        Layout.fillWidth: true
        visible: !card.cellCollapsed
        spacing: Kirigami.Units.smallSpacing

        CodeEditorBox {
            id: luaEditorBox
            document: card.document
            cellRow: card.cellRow
            sourceText: card.cellInput
            syntaxDefinition: "Lua"
            accessibleName: i18n("Lua cell input")
            placeholderText: i18n("Enter Lua code… (Shift+Enter evaluate · smax.get / smax.set share symbols)")
            minHeight: Kirigami.Units.gridUnit * 2.6
            onActivated: {
                card.activated()
                Workspace.setInspectorCellId(card.cellId)
                card.focusedEditorChanged(luaEditorBox.editor)
            }
            onShiftEnterPressed: card.document.evaluateCell(card.cellRow)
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
