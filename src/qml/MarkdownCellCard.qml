import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

CellCardFrame {
    id: card

    required property string cellInput
    required property bool cellEditing
    property bool isActive: false

    signal activated()

    function focusPrimaryEditor() {
        if (card.cellEditing && mdEditorLoader.item && mdEditorLoader.item.editor) {
            mdEditorLoader.item.editor.forceActiveFocus()
        }
    }

    railColor: (card.isActive || (mdEditorLoader.item && mdEditorLoader.item.editorActiveFocus))
               ? Kirigami.Theme.highlightColor
               : "transparent"
    onTitleActivated: card.activated()

    headerLeading: [
        Kirigami.Icon {
            source: "document-edit"
            implicitWidth: Kirigami.Units.iconSizes.small
            implicitHeight: Kirigami.Units.iconSizes.small
        },
        Controls.Label {
            text: i18n("Note")
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.disabledTextColor
        }
    ]

    headerTrailing: [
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
    ]

    Connections {
        target: card
        function onCellEditingChanged() {
            if (card.cellEditing && !card.cellCollapsed) {
                Qt.callLater(() => card.focusPrimaryEditor())
            }
        }
        function onCellInputChanged() {
            if (mdEditorLoader.item) mdEditorLoader.item.syncFromModel(card.cellInput)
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
        sourceComponent: CodeEditorBox {
            document: card.document
            cellRow: card.cellRow
            sourceText: card.cellInput
            syntaxDefinition: "Markdown"
            accessibleName: i18n("Markdown cell input")
            minHeight: Kirigami.Units.gridUnit * 4
            onActivated: card.activated()
            onShiftEnterPressed: card.document.cells.setEditing(card.cellRow, false)
        }
    }
}
