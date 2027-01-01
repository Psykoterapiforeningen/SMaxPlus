import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

RowLayout {
    id: editor

    required property NotebookDocument document
    required property int cellRow
    required property string cellTitle
    required property string cellSummary
    required property bool cellCollapsed
    property bool monospaceFallback: false

    property bool editing: false
    readonly property string displayTitle: {
        const trimmed = cellTitle.trim()
        const nl = trimmed.indexOf("\n")
        return nl >= 0 ? trimmed.substring(0, nl) : trimmed
    }
    readonly property bool hasCustomTitle: displayTitle.length > 0

    signal activated()

    Layout.fillWidth: true
    Layout.minimumWidth: editor.editing ? Kirigami.Units.gridUnit * 5 : 0
    spacing: Kirigami.Units.smallSpacing / 2

    function startEditing() {
        editor.activated()
        titleField.text = editor.cellTitle
        editor.editing = true
        Qt.callLater(() => {
            if (editor.editing) {
                titleField.forceActiveFocus()
                titleField.selectAll()
            }
        })
    }

    function commitEdit() {
        if (!editor.editing) return
        editor.editing = false
        const trimmed = titleField.text.trim()
        if (editor.document && trimmed !== editor.cellTitle) {
            editor.document.cells.updateTitle(editor.cellRow, trimmed)
        }
    }

    function cancelEdit() {
        if (!editor.editing) return
        editor.editing = false
        titleField.text = editor.cellTitle
    }

    Connections {
        target: editor
        function onCellTitleChanged() {
            if (!editor.editing && titleField.text !== editor.cellTitle) {
                titleField.text = editor.cellTitle
            }
        }
    }

    Item {
        id: displayContainer
        visible: !editor.editing
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        implicitHeight: Math.max(titleLabel.implicitHeight, Kirigami.Units.gridUnit)

        readonly property bool showHoverHint: !editor.hasCustomTitle && !editor.cellCollapsed && titleMouseArea.containsMouse

        Controls.Label {
            id: titleLabel
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            textFormat: Text.PlainText
            elide: Text.ElideRight
            text: editor.hasCustomTitle
                  ? editor.displayTitle
                  : (editor.cellCollapsed
                     ? editor.cellSummary
                     : (displayContainer.showHoverHint ? i18n("Add title…") : ""))
            font.weight: editor.hasCustomTitle ? Font.Medium : Font.Normal
            font.family: (!editor.hasCustomTitle && editor.cellCollapsed && editor.monospaceFallback)
                         ? Kirigami.Theme.fixedWidthFont.family
                         : Kirigami.Theme.defaultFont.family
            color: editor.hasCustomTitle ? Kirigami.Theme.textColor : Kirigami.Theme.disabledTextColor
        }

        MouseArea {
            id: titleMouseArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.IBeamCursor
            onClicked: editor.startEditing()
        }
    }

    Controls.ToolButton {
        id: renameButton
        visible: !editor.editing
        icon.name: "edit-rename"
        display: Controls.AbstractButton.IconOnly
        Accessible.name: editor.hasCustomTitle ? i18n("Edit cell title") : i18n("Add cell title")
        Controls.ToolTip.visible: hovered || activeFocus
        Controls.ToolTip.text: Accessible.name
        onClicked: editor.startEditing()
    }

    Controls.TextField {
        id: titleField
        visible: editor.editing
        Layout.fillWidth: true
        Layout.minimumWidth: Kirigami.Units.gridUnit * 5
        placeholderText: i18n("Cell title…")
        Accessible.name: i18n("Cell title")
        onAccepted: editor.commitEdit()
        onEditingFinished: editor.commitEdit()
        Keys.onShortcutOverride: (event) => {
            if (event.key === Qt.Key_Escape && editor.editing) {
                event.accepted = true
            }
        }
        Keys.onEscapePressed: (event) => {
            event.accepted = true
            editor.cancelEdit()
        }
    }
}
