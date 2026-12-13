import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Rectangle {
    id: panel

    required property string panelSide // "left" or "right"
    required property var viewIds
    required property string activeViewId
    property NotebookDocument document: null
    property string inspectorCellId: ""
    property Item dragLayer: null

    signal viewActivated(string viewId)
    signal moveViewRequested(string viewId, string targetSide, int targetIndex)
    signal hideViewRequested(string viewId)
    signal hidePanelRequested()
    signal tabDragStarted(string viewId, string sourceSide)
    signal tabDragEnded()
    signal insertSnippet(string snippet)
    signal tryExample(string maximaExpr)
    signal selectCell(int row)
    signal requestExportPlot(int row, string format)

    readonly property string oppositeSide: panelSide === "left" ? "right" : "left"

    function viewTitle(id) {
        if (id === "palette") return i18n("Palette")
        if (id === "outline") return i18n("Outline")
        if (id === "pages") return i18n("Pages")
        if (id === "inspector") return i18n("Inspector")
        if (id === "symbols") return i18n("Symbols")
        if (id === "reference") return i18n("Reference")
        return id
    }

    function viewIcon(id) {
        if (id === "palette") return "accessories-calculator"
        if (id === "outline") return "view-list-tree"
        if (id === "pages") return "document-multiple"
        if (id === "inspector") return "document-properties"
        if (id === "symbols") return "code-variable"
        if (id === "reference") return "help-contents"
        return "view-list-details"
    }

    color: Kirigami.Theme.backgroundColor
    clip: true

    // Breeze subtle inner divider on the edge facing the notebook
    Rectangle {
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: panel.panelSide === "left" ? parent.right : undefined
        anchors.left: panel.panelSide === "right" ? parent.left : undefined
        width: 1
        color: Kirigami.Theme.disabledTextColor
        opacity: 0.25
        z: 2
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Controls.ButtonGroup { id: dockTabs }

        // Panel header with draggable tabs + Hide-panel control
        Controls.ToolBar {
            id: panelHeader
            Layout.fillWidth: true
            padding: Kirigami.Units.smallSpacing / 2

            contentItem: RowLayout {
                spacing: 2

                Flickable {
                    id: tabFlick
                    Layout.fillWidth: true
                    implicitHeight: tabStripRow.implicitHeight
                                   + (tabStripRow.implicitWidth > width ? tabScrollBar.implicitHeight : 0)
                    contentWidth: tabStripRow.implicitWidth
                    contentHeight: tabStripRow.implicitHeight
                    flickableDirection: Flickable.HorizontalFlick
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    function revealActiveTab() {
                        const tab = tabRepeater.itemAt(panel.viewIds.indexOf(panel.activeViewId))
                        if (!tab || width <= 0) return
                        if (tab.x < contentX) contentX = tab.x
                        else if (tab.x + tab.width > contentX + width)
                            contentX = Math.min(tab.x, tab.x + tab.width - width)
                    }
                    onWidthChanged: Qt.callLater(revealActiveTab)
                    onContentWidthChanged: Qt.callLater(revealActiveTab)
                    Connections {
                        target: panel
                        function onActiveViewIdChanged() { Qt.callLater(tabFlick.revealActiveTab) }
                    }

                    Controls.ScrollBar.horizontal: Controls.ScrollBar {
                        id: tabScrollBar
                        policy: Controls.ScrollBar.AsNeeded
                    }

                    WheelHandler {
                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                        onWheel: (event) => {
                            const delta = event.angleDelta.x !== 0 ? event.angleDelta.x : event.angleDelta.y
                            const maxX = Math.max(0, tabFlick.contentWidth - tabFlick.width)
                            if (maxX <= 0) {
                                event.accepted = false
                                return
                            }
                            tabFlick.contentX = Math.max(0, Math.min(maxX, tabFlick.contentX - delta * 0.5))
                            event.accepted = true
                        }
                    }

                    Row {
                        id: tabStripRow
                        spacing: 2

                        Repeater {
                            id: tabRepeater
                            model: panel.viewIds
                            delegate: Item {
                                id: tabDelegate
                                required property string modelData
                                required property int index

                                readonly property bool isCurrent: panel.activeViewId === modelData
                                implicitWidth: tabBtn.implicitWidth
                                implicitHeight: tabBtn.implicitHeight

                                Controls.ToolButton {
                                    id: tabBtn
                                    text: panel.viewTitle(tabDelegate.modelData)
                                    icon.name: panel.viewIcon(tabDelegate.modelData)
                                    checked: tabDelegate.isCurrent
                                    checkable: true
                                    Controls.ButtonGroup.group: dockTabs
                                    display: Controls.AbstractButton.TextBesideIcon
                                    font: Kirigami.Theme.defaultFont
                                    implicitHeight: hidePanelBtn.implicitHeight
                                    opacity: dragArea.dragging ? 0.45 : 1.0
                                    onClicked: panel.viewActivated(tabDelegate.modelData)

                                    // Breeze active tab bottom accent indicator
                                    Rectangle {
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.bottom: parent.bottom
                                        height: 2
                                        visible: tabDelegate.isCurrent
                                        color: Kirigami.Theme.highlightColor
                                    }
                                }

                                // Drag & context-menu overlay for reordering and moving tabs between panels
                                MouseArea {
                                    id: dragArea
                                    anchors.fill: parent
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    property point pressPos: Qt.point(0, 0)
                                    property bool dragging: false
                                    property Item dragProxy: null

                                    Component.onDestruction: {
                                        if (dragProxy) {
                                            dragProxy.destroy()
                                            dragProxy = null
                                        }
                                    }

                                    onPressed: (mouse) => {
                                        if (mouse.button === Qt.RightButton) {
                                            tabContextMenu.popup()
                                            return
                                        }
                                        pressPos = Qt.point(mouse.x, mouse.y)
                                        dragging = false
                                    }

                                    onPositionChanged: (mouse) => {
                                        if (!(mouse.buttons & Qt.LeftButton)) return
                                        const dx = mouse.x - pressPos.x
                                        const dy = mouse.y - pressPos.y
                                        if (!dragging && (dx * dx + dy * dy) > 64) {
                                            dragging = true
                                            const host = panel.dragLayer ? panel.dragLayer : panel
                                            const pt = dragArea.mapToItem(host, mouse.x, mouse.y)
                                            dragProxy = dragChipComponent.createObject(host, {
                                                viewId: tabDelegate.modelData,
                                                sourceSide: panel.panelSide,
                                                labelText: panel.viewTitle(tabDelegate.modelData),
                                                iconName: panel.viewIcon(tabDelegate.modelData),
                                                x: pt.x - 48,
                                                y: pt.y - 16
                                            })
                                            panel.tabDragStarted(tabDelegate.modelData, panel.panelSide)
                                        }
                                        if (dragging && dragProxy) {
                                            const host = panel.dragLayer ? panel.dragLayer : panel
                                            const pt = dragArea.mapToItem(host, mouse.x, mouse.y)
                                            dragProxy.x = pt.x - dragProxy.width * 0.5
                                            dragProxy.y = pt.y - dragProxy.height * 0.5
                                        }
                                    }

                                    onReleased: (mouse) => {
                                        if (mouse.button !== Qt.LeftButton) return
                                        if (dragging && dragProxy) {
                                            // Capture locals before Drag.drop() because reordering/moving
                                            // updates panel.viewIds and destroys this delegate synchronously.
                                            const proxy = dragProxy
                                            const hostPanel = panel
                                            dragProxy = null
                                            dragging = false
                                            proxy.Drag.drop()
                                            proxy.destroy()
                                            hostPanel.tabDragEnded()
                                        } else {
                                            panel.viewActivated(tabDelegate.modelData)
                                        }
                                    }

                                    onCanceled: {
                                        if (dragProxy) {
                                            dragProxy.destroy()
                                            dragProxy = null
                                        }
                                        if (dragging) {
                                            dragging = false
                                            panel.tabDragEnded()
                                        }
                                    }
                                }

                                Controls.Menu {
                                    id: tabContextMenu
                                    Controls.MenuItem {
                                        text: i18n("Move Tab Left")
                                        icon.name: "go-previous"
                                        visible: panel.viewIds.length > 1
                                        enabled: tabDelegate.index > 0
                                        height: visible ? implicitHeight : 0
                                        onTriggered: panel.moveViewRequested(tabDelegate.modelData, panel.panelSide, tabDelegate.index - 1)
                                    }
                                    Controls.MenuItem {
                                        text: i18n("Move Tab Right")
                                        icon.name: "go-next"
                                        visible: panel.viewIds.length > 1
                                        enabled: tabDelegate.index + 1 < panel.viewIds.length
                                        height: visible ? implicitHeight : 0
                                        onTriggered: panel.moveViewRequested(tabDelegate.modelData, panel.panelSide, tabDelegate.index + 1)
                                    }
                                    Controls.MenuSeparator {
                                        visible: panel.viewIds.length > 1
                                        height: visible ? implicitHeight : 0
                                    }
                                    Controls.MenuItem {
                                        text: panel.panelSide === "left"
                                              ? i18n("Move to Right Panel")
                                              : i18n("Move to Left Panel")
                                        icon.name: panel.panelSide === "left" ? "go-next" : "go-previous"
                                        onTriggered: panel.moveViewRequested(tabDelegate.modelData, panel.oppositeSide, -1)
                                    }
                                    Controls.MenuItem {
                                        text: i18n("Hide %1", panel.viewTitle(tabDelegate.modelData))
                                        icon.name: "view-hidden"
                                        onTriggered: panel.hideViewRequested(tabDelegate.modelData)
                                    }
                                }
                            }
                        }
                    }

                    // Visual drop insertion indicator for reordering / docking tabs
                    Rectangle {
                        id: tabDropIndicator
                        visible: tabStripDropArea.hasValidDropTarget
                        y: 2
                        height: Math.max(0, tabStripRow.height - 4)
                        width: 3
                        radius: 1.5
                        color: Kirigami.Theme.highlightColor
                        z: 20
                        x: Math.max(tabFlick.contentX, Math.min(tabFlick.contentX + tabFlick.width - width,
                            tabStripDropArea.dropIndicatorRowX - 1))
                    }
                }

                // Hide this panel button
                Controls.ToolButton {
                    id: hidePanelBtn
                    Layout.alignment: Qt.AlignTop
                    icon.name: panel.panelSide === "left" ? "sidebar-collapse-left" : "sidebar-collapse-right"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: Controls.ToolTip.text
                    Controls.ToolTip.visible: hovered || activeFocus
                    Controls.ToolTip.text: panel.panelSide === "left"
                                           ? i18n("Hide Left Panel")
                                           : i18n("Hide Right Panel")
                    onClicked: panel.hidePanelRequested()
                }
            }
        }

        // Active docked view content
        Loader {
            id: viewLoader
            Layout.fillWidth: true
            Layout.fillHeight: true
            sourceComponent: {
                if (panel.activeViewId === "palette") return paletteComp
                if (panel.activeViewId === "outline") return outlineComp
                if (panel.activeViewId === "pages") return pagesComp
                if (panel.activeViewId === "inspector") return inspectorComp
                if (panel.activeViewId === "symbols") return symbolsComp
                if (panel.activeViewId === "reference") return referenceComp
                return null
            }
        }
    }

    // Drop target over header tab strip for both same-panel reordering and positional cross-panel docking
    DropArea {
        id: tabStripDropArea
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: panelHeader.height
        keys: ["smax-dock-tab"]
        z: 15

        property int dropTargetIndex: -1
        property real dropIndicatorRowX: 0
        readonly property bool hasValidDropTarget: containsDrag && dropTargetIndex >= 0

        function updateDropTarget(dragEvent) {
            if (!dragEvent || !dragEvent.source || !dragEvent.source.viewId) {
                dropTargetIndex = -1
                return
            }
            const count = tabRepeater.count
            const rx = tabStripDropArea.mapToItem(tabStripRow, dragEvent.x, 0).x
            const sameSide = (dragEvent.source.sourceSide === panel.panelSide)

            if (sameSide) {
                if (count <= 1) {
                    dropTargetIndex = -1
                    return
                }
                const srcIdx = panel.viewIds.indexOf(dragEvent.source.viewId)
                if (srcIdx < 0) {
                    dropTargetIndex = -1
                    return
                }
                let hoverIdx = count - 1
                for (let i = 0; i < count; ++i) {
                    const item = tabRepeater.itemAt(i)
                    if (!item) continue
                    if (rx <= item.x + item.width + tabStripRow.spacing * 0.5) {
                        hoverIdx = i
                        break
                    }
                }
                if (hoverIdx === srcIdx) {
                    dropTargetIndex = -1
                    return
                }
                const targetItem = tabRepeater.itemAt(hoverIdx)
                dropTargetIndex = hoverIdx
                if (targetItem) {
                    dropIndicatorRowX = (hoverIdx > srcIdx)
                                        ? (targetItem.x + targetItem.width)
                                        : targetItem.x
                }
            } else {
                let slot = count
                for (let i = 0; i < count; ++i) {
                    const item = tabRepeater.itemAt(i)
                    if (!item) continue
                    if (rx < item.x + item.width * 0.5) {
                        slot = i
                        break
                    }
                }
                dropTargetIndex = slot
                if (slot < count && tabRepeater.itemAt(slot)) {
                    dropIndicatorRowX = tabRepeater.itemAt(slot).x
                } else {
                    dropIndicatorRowX = tabStripRow.width
                }
            }
        }

        onEntered: (drag) => updateDropTarget(drag)
        onPositionChanged: (drag) => updateDropTarget(drag)
        onExited: dropTargetIndex = -1

        onDropped: (drop) => {
            updateDropTarget(drop)
            if (drop.source && drop.source.viewId && dropTargetIndex >= 0) {
                const idx = dropTargetIndex
                dropTargetIndex = -1
                panel.moveViewRequested(drop.source.viewId, panel.panelSide, idx)
                drop.accept(Qt.MoveAction)
            } else {
                dropTargetIndex = -1
            }
        }
    }

    // Drop target on panel body to accept tabs dragged from the opposite panel
    DropArea {
        id: panelDropArea
        anchors.fill: parent
        anchors.topMargin: panelHeader.height
        keys: ["smax-dock-tab"]
        z: 10

        readonly property bool acceptingDrag: containsDrag && drag.source && drag.source.sourceSide !== panel.panelSide

        onDropped: (drop) => {
            if (drop.source && drop.source.viewId && drop.source.sourceSide !== panel.panelSide) {
                panel.moveViewRequested(drop.source.viewId, panel.panelSide, -1)
                drop.accept(Qt.MoveAction)
            }
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: Kirigami.Units.smallSpacing
            visible: panelDropArea.acceptingDrag
            radius: Kirigami.Units.cornerRadius
            color: Qt.rgba(Kirigami.Theme.highlightColor.r,
                           Kirigami.Theme.highlightColor.g,
                           Kirigami.Theme.highlightColor.b, 0.16)
            border.width: 2
            border.color: Kirigami.Theme.highlightColor

            Controls.Label {
                anchors.centerIn: parent
                text: panel.panelSide === "left"
                      ? i18n("Drop tab to dock in Left Panel")
                      : i18n("Drop tab to dock in Right Panel")
                font.bold: true
                color: Kirigami.Theme.highlightColor
            }
        }
    }

    // Floating Breeze tab chip created while dragging
    Component {
        id: dragChipComponent
        Rectangle {
            id: chip
            property string viewId: ""
            property string sourceSide: ""
            property string labelText: ""
            property string iconName: ""

            width: chipRow.implicitWidth + Kirigami.Units.largeSpacing * 2
            height: chipRow.implicitHeight + Kirigami.Units.mediumSpacing
            radius: Kirigami.Units.cornerRadius
            color: Kirigami.Theme.backgroundColor
            border.width: 2
            border.color: Kirigami.Theme.highlightColor
            opacity: 0.92
            z: 999

            Drag.active: true
            Drag.keys: ["smax-dock-tab"]
            Drag.hotSpot.x: width * 0.5
            Drag.hotSpot.y: height * 0.5

            RowLayout {
                id: chipRow
                anchors.centerIn: parent
                spacing: Kirigami.Units.smallSpacing
                Kirigami.Icon {
                    source: chip.iconName
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                }
                Controls.Label {
                    text: chip.labelText
                    font.bold: true
                    color: Kirigami.Theme.textColor
                }
            }
        }
    }

    Component {
        id: paletteComp
        PaletteView {
            onInsertSnippet: (s) => panel.insertSnippet(s)
        }
    }

    Component {
        id: pagesComp
        PagesView { document: panel.document }
    }

    Component {
        id: outlineComp
        OutlineView {
            document: panel.document
            onSelectCell: (r) => panel.selectCell(r)
        }
    }

    Component {
        id: inspectorComp
        InspectorView {
            document: panel.document
            cellId: panel.inspectorCellId
            onRequestExportPlot: (r, fmt) => panel.requestExportPlot(r, fmt)
            onSelectCell: (r) => panel.selectCell(r)
        }
    }

    Component {
        id: symbolsComp
        SymbolsView {
            document: panel.document
            onInsertSymbol: (s) => panel.insertSnippet(s)
        }
    }

    Component {
        id: referenceComp
        ReferenceView {
            document: panel.document
            onInsertSnippet: (s) => panel.insertSnippet(s)
            onTryExample: (expr) => panel.tryExample(expr)
        }
    }
}
