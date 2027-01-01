import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.syntaxhighlighting as SyntaxHighlighting
import dk.insanitysmp.smaxplus 1.0
import "EditorFocus.js" as EditorFocus

Rectangle {
    id: frame

    property NotebookDocument document: null
    property int cellRow: -1
    property string sourceText: ""
    property string syntaxDefinition: ""
    property string accessibleName: ""
    property string placeholderText: ""
    property real minHeight: Kirigami.Units.gridUnit * 3.5
    property bool navigateOnTab: false
    property alias editor: textArea
    readonly property bool editorActiveFocus: textArea.activeFocus

    signal activated()
    signal shiftEnterPressed()
    signal extraKeyPressed(var event)

    function syncFromModel(value) {
        EditorFocus.syncTextPreservingCursor(textArea, value)
    }

    Layout.fillWidth: true
    implicitHeight: Math.max(minHeight, textArea.implicitHeight + Kirigami.Units.smallSpacing)
    radius: Kirigami.Units.cornerRadius
    color: Kirigami.Theme.alternateBackgroundColor
    border.width: textArea.activeFocus ? 2 : 1
    border.color: textArea.activeFocus ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor

    Controls.TextArea {
        id: textArea
        anchors.fill: parent
        Accessible.name: frame.accessibleName
        text: frame.sourceText
        placeholderText: frame.placeholderText
        wrapMode: TextEdit.Wrap
        selectByMouse: true
        font.family: Kirigami.Theme.fixedWidthFont.family
        font.pointSize: AppSettings.editorFontSize
        background: null
        padding: Kirigami.Units.smallSpacing

        onActiveFocusChanged: if (activeFocus) frame.activated()
        onTextChanged: {
            if (text !== frame.sourceText && frame.document && frame.cellRow >= 0) {
                frame.document.cells.updateInput(frame.cellRow, text)
            }
        }

        Keys.onPressed: (event) => {
            if (EditorFocus.move(textArea, event, frame.navigateOnTab)) return
            if (event.matches(StandardKey.Undo)) {
                event.accepted = true
                if (frame.document && frame.document.canUndo) frame.document.undo()
                return
            }
            if (event.matches(StandardKey.Redo)) {
                event.accepted = true
                if (frame.document && frame.document.canRedo) frame.document.redo()
                return
            }
            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                && (event.modifiers & Qt.ShiftModifier)) {
                event.accepted = true
                frame.shiftEnterPressed()
                return
            }
            frame.extraKeyPressed(event)
        }

        SyntaxHighlighting.SyntaxHighlighter {
            textEdit: textArea
            definition: frame.syntaxDefinition
        }
    }
}
