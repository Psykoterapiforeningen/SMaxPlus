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
    required property string cellId
    required property int cellRow
    required property string cellInput
    required property bool cellEditing
    required property bool cellCollapsed
    required property string cellSummary
    required property string cellTitle
    property bool isActive: false

    signal activated()

    function focusPrimaryEditor() {
        if (card.cellEditing && mdEditorLoader.item && mdEditorLoader.item.editor) {
            mdEditorLoader.item.editor.forceActiveFocus()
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
        color: (card.isActive || (mdEditorLoader.item && mdEditorLoader.item.editorActiveFocus))
               ? Kirigami.Theme.highlightColor
               : "transparent"
    }

    Connections {
        target: card
        function onCellEditingChanged() {
            if (card.cellEditing && !card.cellCollapsed) {
                Qt.callLater(() => {
                    if (card.cellEditing && !card.cellCollapsed && mdEditorLoader.item && mdEditorLoader.item.editor) {
                        mdEditorLoader.item.editor.forceActiveFocus()
                    }
                })
            }
        }
        function onCellInputChanged() {
            const editor = mdEditorLoader.item ? mdEditorLoader.item.editor : null
            if (editor && editor.text !== card.cellInput) {
                const pos = Math.min(editor.cursorPosition, card.cellInput.length)
                editor.text = card.cellInput
                editor.cursorPosition = pos
            }
        }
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

            Kirigami.Icon {
                source: "document-edit"
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
            }

            Controls.Label {
                text: i18n("Note")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }

            CellTitleEditor {
                document: card.document
                cellRow: card.cellRow
                cellTitle: card.cellTitle
                cellSummary: card.cellSummary
                cellCollapsed: card.cellCollapsed
                onActivated: card.activated()
            }

            Controls.ToolButton {
                visible: !card.cellCollapsed
                icon.name: card.cellEditing ? "view-preview" : "document-edit"
                text: card.cellEditing ? i18n("Done") : i18n("Edit")
                display: Controls.AbstractButton.TextBesideIcon
                onClicked: {
                    card.activated()
                    card.document.cells.setEditing(card.cellRow, !card.cellEditing)
                }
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

        // Rendered Markdown view
        Controls.Label {
            Layout.fillWidth: true
            visible: !card.cellCollapsed && !card.cellEditing
            textFormat: Text.MarkdownText
            text: card.cellInput
            wrapMode: Text.WordWrap
            color: Kirigami.Theme.textColor

            MouseArea {
                anchors.fill: parent
                onClicked: card.activated()
                onDoubleClicked: {
                    card.activated()
                    card.document.cells.setEditing(card.cellRow, true)
                }
            }
        }

        // Markdown editor (instantiated lazily while editing)
        Loader {
            id: mdEditorLoader
            Layout.fillWidth: true
            active: !card.cellCollapsed && card.cellEditing
            visible: active
            sourceComponent: Rectangle {
                property alias editor: mdEditor
                readonly property bool editorActiveFocus: mdEditor.activeFocus

                implicitHeight: Math.max(Kirigami.Units.gridUnit * 4, mdEditor.implicitHeight + Kirigami.Units.smallSpacing)
                radius: Kirigami.Units.cornerRadius
                color: Kirigami.Theme.alternateBackgroundColor
                border.width: mdEditor.activeFocus ? 2 : 1
                border.color: mdEditor.activeFocus ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor

                Controls.TextArea {
                    id: mdEditor
                    Accessible.name: i18n("Markdown cell input")
                    anchors.fill: parent
                    text: card.cellInput
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                    font.family: Kirigami.Theme.fixedWidthFont.family
                    font.pointSize: AppSettings.editorFontSize
                    background: null
                    padding: Kirigami.Units.smallSpacing

                    onActiveFocusChanged: if (activeFocus) card.activated()

                    onTextChanged: {
                        if (text !== card.cellInput && card.document) {
                            card.document.cells.updateInput(card.cellRow, text)
                        }
                    }

                    Keys.onPressed: (event) => {
                        if (EditorFocus.move(mdEditor, event, false)) return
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
                            card.document.cells.setEditing(card.cellRow, false)
                        }
                    }

                    SyntaxHighlighting.SyntaxHighlighter {
                        textEdit: mdEditor
                        definition: "Markdown"
                    }
                }
            }
        }
    }
}
