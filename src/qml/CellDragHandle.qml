import QtQuick
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami

// Grip that lets the user drag a cell to a new position in the notebook.
Item {
    id: handle

    property var document: null
    property int cellRow: -1

    property var _list: null
    property int _targetRow: -1
    readonly property bool dragging: area.pressed

    Component.onDestruction: {
        handle._targetRow = -1
        handle._list = null
    }

    implicitWidth: Kirigami.Units.iconSizes.smallMedium + Kirigami.Units.smallSpacing
    implicitHeight: Kirigami.Units.iconSizes.smallMedium + Kirigami.Units.smallSpacing

    Accessible.role: Accessible.Button
    Accessible.name: i18n("Drag to move cell")

    function findList() {
        let p = handle.parent
        while (p) {
            if (typeof p.indexAt === "function" && p.contentItem) {
                return p
            }
            p = p.parent
        }
        return null
    }

    function updateTarget() {
        const list = handle._list
        if (!list) {
            return
        }
        const pos = handle.mapToItem(list.contentItem, area.mouseX, area.mouseY)
        let row = list.indexAt(list.width / 2, pos.y)
        if (row < 0) {
            row = list.indexAt(list.width / 2, pos.y + list.spacing + 1)
        }
        if (row < 0) {
            row = pos.y < list.originY ? 0 : list.count - 1
        }
        handle._targetRow = row
        const item = list.itemAtIndex(row)
        if (item) {
            indicator.y = (row > handle.cellRow ? item.y + item.height : item.y) - indicator.height / 2
            indicator.width = list.width
        }
    }

    Kirigami.Icon {
        anchors.centerIn: parent
        width: Kirigami.Units.iconSizes.small
        height: Kirigami.Units.iconSizes.small
        source: "handle-sort-symbolic"
        color: Kirigami.Theme.textColor
        isMask: true
    }

    Rectangle {
        id: indicator
        parent: handle._list ? handle._list.contentItem : handle
        visible: area.pressed && handle._targetRow >= 0 && handle._targetRow !== handle.cellRow
        height: Math.max(2, Kirigami.Units.smallSpacing / 2)
        radius: height / 2
        color: Kirigami.Theme.highlightColor
        z: 1000
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        preventStealing: true

        Controls.ToolTip.visible: containsMouse && !pressed
        Controls.ToolTip.text: i18n("Drag to move cell")

        onPressed: {
            handle._list = handle.findList()
            handle._targetRow = -1
        }
        onPositionChanged: if (pressed) handle.updateTarget()
        onReleased: {
            const target = handle._targetRow
            handle._targetRow = -1
            if (handle.document && target >= 0 && target !== handle.cellRow) {
                handle.document.moveCellTo(handle.cellRow, target)
            }
        }
        onCanceled: handle._targetRow = -1
    }

    // Scroll the notebook while dragging near its top or bottom edge.
    Timer {
        interval: 30
        repeat: true
        running: area.pressed && handle._list !== null
        onTriggered: {
            const list = handle._list
            const y = handle.mapToItem(list, area.mouseX, area.mouseY).y
            const edge = Kirigami.Units.gridUnit * 2
            let dy = 0
            if (y < edge) {
                dy = -Math.min(24, (edge - y) / 2 + 2)
            } else if (y > list.height - edge) {
                dy = Math.min(24, (y - (list.height - edge)) / 2 + 2)
            }
            if (dy !== 0) {
                const maxY = Math.max(list.originY, list.originY + list.contentHeight - list.height)
                list.contentY = Math.max(list.originY, Math.min(maxY, list.contentY + dy))
                handle.updateTarget()
            }
        }
    }
}
