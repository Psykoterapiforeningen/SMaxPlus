import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Kirigami.AbstractCard {
    id: frame

    required property NotebookDocument document
    required property string cellId
    required property int cellRow
    required property bool cellCollapsed
    required property string cellSummary
    required property string cellTitle
    property bool monospaceFallback: false
    property color railColor: "transparent"
    property real railOpacity: 1.0
    property bool showMoveButtons: true
    property alias headerLeading: leadingRow.data
    property alias headerTrailing: trailingRow.data
    default property alias bodyData: rootColumn.data

    signal titleActivated()

    showClickFeedback: false

    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 3
        radius: 1.5
        color: frame.railColor
        opacity: frame.railOpacity
    }

    contentItem: ColumnLayout {
        id: rootColumn
        spacing: Kirigami.Units.smallSpacing

        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            IconToolButton {
                icon.name: frame.cellCollapsed ? "go-next" : "go-down"
                tooltipText: frame.cellCollapsed ? i18n("Expand cell") : i18n("Collapse cell")
                onClicked: frame.document.cells.setCollapsed(frame.cellRow, !frame.cellCollapsed)
            }

            RowLayout {
                id: leadingRow
                spacing: Kirigami.Units.smallSpacing
            }

            CellTitleEditor {
                document: frame.document
                cellRow: frame.cellRow
                cellTitle: frame.cellTitle
                cellSummary: frame.cellSummary
                cellCollapsed: frame.cellCollapsed
                monospaceFallback: frame.monospaceFallback
                onActivated: frame.titleActivated()
            }

            RowLayout {
                id: trailingRow
                spacing: Kirigami.Units.smallSpacing
            }

            CellPageMoveButton {
                document: frame.document
                cellId: frame.cellId
            }

            CellDragHandle {
                document: frame.document
                cellRow: frame.cellRow
            }

            IconToolButton {
                visible: frame.showMoveButtons
                icon.name: "go-up"
                tooltipText: i18n("Move cell up")
                enabled: frame.cellRow > 0
                onClicked: frame.document.moveCellUp(frame.cellRow)
            }

            IconToolButton {
                visible: frame.showMoveButtons
                icon.name: "go-down"
                tooltipText: i18n("Move cell down")
                enabled: frame.document && frame.cellRow + 1 < frame.document.cells.count
                onClicked: frame.document.moveCellDown(frame.cellRow)
            }

            IconToolButton {
                icon.name: "edit-delete"
                tooltipText: i18n("Delete cell")
                onClicked: frame.document.removeCell(frame.cellRow)
            }
        }
    }
}
