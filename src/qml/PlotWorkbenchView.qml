import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Controls.ScrollView {
    id: root

    property NotebookDocument document: null
    property string cellId: ""
    property int refreshTick: 0
    property bool scriptExpanded: false

    signal requestExportPlot(int row, string format)

    clip: true
    contentWidth: availableWidth
    Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff

    readonly property int targetRow: {
        void(refreshTick)
        if (!document) return -1
        if (cellId.length > 0) {
            const idx = document.cells.count > 0 ? Workspace.inspectorCellRow : -1
            if (idx >= 0) return idx
        }
        const n = document.cells.count
        for (let i = 0; i < n; ++i) {
            const m = document.cells.getCellMap(i)
            if (m.cellType === 1 || (m.capturedPlotScript && m.capturedPlotScript.length > 0)) {
                return i
            }
        }
        return -1
    }

    readonly property var targetCell: {
        void(refreshTick)
        if (!document || targetRow < 0) return null
        return document.cells.getCellMap(targetRow)
    }

    Connections {
        target: root.document
        function onPlotUpdated() { root.refreshTick++ }
        function onDirtyChanged() { root.refreshTick++ }
    }

    Connections {
        target: root.document ? root.document.cells : null
        function onDataChanged() { root.refreshTick++ }
        function onCountChanged() { root.refreshTick++ }
    }

    ColumnLayout {
        width: root.availableWidth
        spacing: Kirigami.Units.mediumSpacing

        Kirigami.PlaceholderMessage {
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.gridUnit * 3
            visible: root.targetCell === null
            icon.name: "office-chart-line"
            text: i18n("No Plot Selected")
            explanation: i18n("Add a Gnuplot cell or run plot2d/plot3d in a Math cell to inspect and control it here.")
            helpfulAction: Kirigami.Action {
                text: i18n("Add Gnuplot Cell")
                icon.name: "list-add"
                onTriggered: {
                    if (root.document) {
                        const id = root.document.addPlotCell()
                        Workspace.setInspectorCellId(id)
                    }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            visible: root.targetCell !== null
            spacing: Kirigami.Units.smallSpacing

            RowLayout {
                Layout.fillWidth: true
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 4
                    elide: Text.ElideRight
                    text: {
                        if (!root.targetCell) return ""
                        if (root.targetCell.cellType === 1) {
                            return root.targetCell.plotTitle && root.targetCell.plotTitle.length > 0
                                   ? root.targetCell.plotTitle
                                   : (root.targetCell.plotExpressions || i18n("Gnuplot Cell"))
                        }
                        return i18n("Maxima Plot [%i%1]", root.targetCell.executionCount || 0)
                    }
                }
                Controls.ToolButton {
                    icon.name: "view-refresh"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Re-render plot")
                    onClicked: if (root.document && root.targetRow >= 0) root.document.renderPlotCell(root.targetRow)
                }
            }

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Kirigami.Units.gridUnit * 16
                radius: Kirigami.Units.cornerRadius
                color: Kirigami.Theme.backgroundColor
                border.width: 1
                border.color: Kirigami.Theme.disabledTextColor

                readonly property string svgPath: {
                    if (!root.targetCell) return ""
                    return root.targetCell.cellType === 1
                           ? (root.targetCell.plotSvgPath || "")
                           : (root.targetCell.capturedPlotSvgPath || "")
                }
                readonly property int svgRev: {
                    if (!root.targetCell) return 0
                    return root.targetCell.cellType === 1
                           ? (root.targetCell.plotRevision || 0)
                           : (root.targetCell.capturedPlotRevision || 0)
                }

                Image {
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    visible: parent.svgPath.length > 0
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    smooth: true
                    sourceSize.width: Math.max(760, Math.round(width * Screen.devicePixelRatio))
                    source: parent.svgPath.length > 0
                            ? ((parent.svgPath.startsWith("/") ? "file://" : "file:///") + parent.svgPath + "?v=" + parent.svgRev)
                            : ""
                }

                Controls.Label {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.largeSpacing * 2
                    visible: parent.svgPath.length === 0
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                    text: AppSettings.gnuplotAvailable
                          ? i18n("Click Plot / Re-render to display the chart.")
                          : i18n("Gnuplot is not installed. Configure Gnuplot in Settings to render graphics.")
                }
            }

            RowLayout {
                Layout.fillWidth: true
                visible: root.targetCell !== null && root.targetCell.cellType === 1 && root.targetCell.plotMode !== "script"
                spacing: Kirigami.Units.smallSpacing

                Controls.Button {
                    icon.name: "zoom-in"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Zoom in")
                    onClicked: root.document.zoomPlotCell(root.targetRow, 0.7)
                }
                Controls.Button {
                    icon.name: "zoom-out"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Zoom out")
                    onClicked: root.document.zoomPlotCell(root.targetRow, 1.4)
                }
                Controls.Button {
                    icon.name: "go-previous"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Pan left")
                    onClicked: root.document.panPlotCell(root.targetRow, -0.2, 0.0)
                }
                Controls.Button {
                    icon.name: "go-next"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Pan right")
                    onClicked: root.document.panPlotCell(root.targetRow, 0.2, 0.0)
                }
                Controls.Button {
                    icon.name: "zoom-original"
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Reset view")
                    onClicked: root.document.resetPlotView(root.targetRow)
                }
            }

            RowLayout {
                Layout.fillWidth: true
                visible: root.targetCell !== null && root.targetCell.cellType === 1 && root.targetCell.plotMode === "plot3d"
                spacing: Kirigami.Units.smallSpacing

                Controls.Label { text: i18n("3D View:") }
                Controls.Button { text: "←"; onClicked: root.document.rotatePlot3D(root.targetRow, 0, -15) }
                Controls.Button { text: "→"; onClicked: root.document.rotatePlot3D(root.targetRow, 0, 15) }
                Controls.Button { text: "↑"; onClicked: root.document.rotatePlot3D(root.targetRow, -10, 0) }
                Controls.Button { text: "↓"; onClicked: root.document.rotatePlot3D(root.targetRow, 10, 0) }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Controls.Button {
                    Layout.fillWidth: true
                    icon.name: "document-export"
                    text: i18n("Export SVG")
                    enabled: AppSettings.gnuplotAvailable
                    onClicked: root.requestExportPlot(root.targetRow, "svg")
                }
                Controls.Button {
                    Layout.fillWidth: true
                    icon.name: "image-x-generic"
                    text: i18n("Export PNG")
                    enabled: AppSettings.gnuplotAvailable
                    onClicked: root.requestExportPlot(root.targetRow, "png")
                }
            }

            Controls.ToolButton {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                flat: true
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: root.scriptExpanded
                                       ? i18n("Collapse Gnuplot script")
                                       : i18n("Expand Gnuplot script")
                Accessible.name: i18n("Gnuplot Script")
                onClicked: root.scriptExpanded = !root.scriptExpanded

                contentItem: RowLayout {
                    spacing: Kirigami.Units.smallSpacing
                    Kirigami.Icon {
                        source: root.scriptExpanded ? "go-down" : "go-next"
                        implicitWidth: Kirigami.Units.iconSizes.small
                        implicitHeight: Kirigami.Units.iconSizes.small
                    }
                    Kirigami.Heading {
                        Layout.fillWidth: true
                        level: 5
                        text: i18n("Gnuplot Script")
                    }
                }
            }

            Controls.TextArea {
                Layout.fillWidth: true
                Layout.minimumHeight: Kirigami.Units.gridUnit * 6
                visible: root.scriptExpanded
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                text: {
                    if (!root.scriptExpanded || !root.targetCell) return ""
                    return root.targetCell.cellType === 1
                           ? (root.targetCell.plotGeneratedScript || root.targetCell.plotRawScript || "")
                           : (root.targetCell.capturedPlotScript || "")
                }
                background: Rectangle {
                    color: Kirigami.Theme.alternateBackgroundColor
                    radius: Kirigami.Units.cornerRadius
                }
            }
        }
    }
}
