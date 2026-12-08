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
    signal moveViewRequested(string viewId, string targetSide)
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
        if (id === "plot") return i18n("Plot")
        if (id === "symbols") return i18n("Symbols")
        if (id === "reference") return i18n("Reference")
        return id
    }

    function viewIcon(id) {
        if (id === "palette") return "accessories-calculator"
        if (id === "outline") return "view-list-tree"
        if (id === "plot") return "office-chart-line"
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

        // Panel header with draggable tabs + Move-to-other-panel + Hide-panel controls
        Controls.ToolBar {
            Layout.fillWidth: true
            padding: Kirigami.Units.smallSpacing / 2

            contentItem: RowLayout {
                spacing: 2

                Flickable {
                    id: tabFlick
                    Layout.fillWidth: true
                    implicitHeight: tabStripRow.implicitHeight
                    contentWidth: tabStripRow.implicitWidth
                    contentHeight: tabStripRow.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    Row {
                        id: tabStripRow
                        spacing: 2

                        Repeater {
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
                                    display: Controls.AbstractButton.TextBesideIcon
                                    font: Kirigami.Theme.smallFont
                                    onClicked: panel.viewActivated(tabDelegate.modelData)

                                    Controls.ToolTip.visible: hovered && !dragArea.dragging
                                    Controls.ToolTip.text: i18n("Click to view • Drag or right-click to move between panels")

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

                                // Drag & context-menu overlay for moving tabs between panels
                                MouseArea {
                                    id: dragArea
                                    anchors.fill: parent
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    property point pressPos: Qt.point(0, 0)
                                    property bool dragging: false
                                    property Item dragProxy: null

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
                                            dragProxy.Drag.drop()
                                            dragProxy.destroy()
                                            dragProxy = null
                                            dragging = false
                                            panel.tabDragEnded()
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
                                        text: panel.panelSide === "left"
                                              ? i18n("Move to Right Panel")
                                              : i18n("Move to Left Panel")
                                        icon.name: panel.panelSide === "left" ? "go-next" : "go-previous"
                                        onTriggered: panel.moveViewRequested(tabDelegate.modelData, panel.oppositeSide)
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
                }

                // Quick 1-click button to move active tab to the opposite panel
                Controls.ToolButton {
                    visible: panel.activeViewId.length > 0
                    icon.name: panel.panelSide === "left" ? "go-next" : "go-previous"
                    display: Controls.AbstractButton.IconOnly
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: panel.panelSide === "left"
                                           ? i18n("Move active tab to Right Panel")
                                           : i18n("Move active tab to Left Panel")
                    onClicked: panel.moveViewRequested(panel.activeViewId, panel.oppositeSide)
                }

                // Hide this panel button
                Controls.ToolButton {
                    icon.name: panel.panelSide === "left" ? "sidebar-collapse-left" : "sidebar-collapse-right"
                    display: Controls.AbstractButton.IconOnly
                    Controls.ToolTip.visible: hovered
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
                if (panel.activeViewId === "plot") return plotComp
                if (panel.activeViewId === "symbols") return symbolsComp
                if (panel.activeViewId === "reference") return referenceComp
                return null
            }
        }
    }

    // Drop target to accept tabs dragged from the opposite panel
    DropArea {
        id: panelDropArea
        anchors.fill: parent
        keys: ["smax-dock-tab"]
        z: 10

        readonly property bool acceptingDrag: containsDrag && drag.source && drag.source.sourceSide !== panel.panelSide

        onDropped: (drop) => {
            if (drop.source && drop.source.viewId && drop.source.sourceSide !== panel.panelSide) {
                panel.moveViewRequested(drop.source.viewId, panel.panelSide)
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
        id: outlineComp
        OutlineView {
            document: panel.document
            onSelectCell: (r) => panel.selectCell(r)
        }
    }

    Component {
        id: plotComp
        PlotWorkbenchView {
            document: panel.document
            cellId: panel.inspectorCellId
            onRequestExportPlot: (r, fmt) => panel.requestExportPlot(r, fmt)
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
