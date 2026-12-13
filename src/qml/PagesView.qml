import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

ColumnLayout {
    id: root

    property NotebookDocument document: null
    property bool showCells: false
    readonly property CellModel cells: document ? document.cells : null
    readonly property int count: cells ? cells.count : 0
    readonly property var titles: cells ? cells.pageTitles : []
    readonly property var sizes: cells && !showCells ? cells.pageSizes : []
    property int menuPage: -1
    property string moveId: ""
    signal selectCell(int row)
    spacing: 0

    function revealCurrentPage() {
        if (!cells) return
        const index = showCells ? cells.outlineIndex(cells.currentPage) : cells.currentPage
        list.positionViewAtIndex(index, ListView.Contain)
    }

    function showPageMenu(button, page) {
        menuPage = page
        pageMenu.popup(button, 0, button.height)
    }

    function rename(page) {
        menuPage = page
        nameField.text = titles[page]
        renameDialog.open()
    }

    function dismissPopups() {
        pageMenu.close()
        moveMenu.close()
        renameDialog.close()
        deleteDialog.close()
    }
    onDocumentChanged: {
        dismissPopups()
        Qt.callLater(revealCurrentPage)
    }
    Connections {
        target: root.cells
        function onPagesChanged() { root.dismissPopups() }
        function onCurrentPageChanged() { Qt.callLater(root.revealCurrentPage) }
    }

    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: root.showCells ? (root.cells ? root.cells.outlineModel : null) : root.titles.length
        Controls.ScrollBar.vertical: Controls.ScrollBar { id: scrollBar }

        delegate: Controls.ItemDelegate {
            id: entry
            required property int index
            required property var model
            readonly property int page: root.showCells ? model.pageIndex : index
            readonly property bool header: !root.showCells || model.sourceRow < 0
            readonly property bool current: header && root.cells && root.cells.currentPage === page
            readonly property string title: root.showCells ? model.entryTitle : (root.titles[page] || "")
            readonly property int cellCount: root.showCells ? model.cellCount : (root.sizes[page] || 0)

            width: list.width - (scrollBar.visible ? scrollBar.width : 0)
            text: header ? title : i18nc("Numbered cell in the outline", "%1. %2", model.cellNumber, title)
            leftPadding: header ? Kirigami.Units.smallSpacing : Kirigami.Units.gridUnit * 2
            rightPadding: Kirigami.Units.smallSpacing
            topPadding: Kirigami.Units.smallSpacing / 2
            bottomPadding: topPadding
            Accessible.name: header ? i18np("%2, one cell", "%2, %1 cells", cellCount, title) : text
            Accessible.selected: current
            Controls.ToolTip.visible: label.truncated && hovered && !options.hovered && !disclosure.hovered
            Controls.ToolTip.text: text
            Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
            onClicked: {
                root.cells.currentPage = page
                if (!header) root.selectCell(model.sourceRow)
            }
            Keys.onPressed: (event) => {
                if (!entry.header) return
                if (event.key === Qt.Key_F2) {
                    root.rename(entry.page)
                    event.accepted = true
                } else if (root.showCells && (event.key === Qt.Key_Right || event.key === Qt.Key_Left)) {
                    if (entry.model.expanded !== (event.key === Qt.Key_Right)) root.cells.togglePage(entry.page)
                    event.accepted = true
                }
            }

            background: Rectangle {
                color: entry.current ? Qt.alpha(Kirigami.Theme.highlightColor, 0.16)
                     : entry.hovered || entry.activeFocus ? Qt.alpha(Kirigami.Theme.textColor, 0.08) : "transparent"
                border.width: entry.visualFocus ? 1 : 0
                border.color: Kirigami.Theme.highlightColor
                Rectangle {
                    visible: entry.current
                    width: 3
                    height: parent.height
                    color: Kirigami.Theme.highlightColor
                }
            }
            contentItem: RowLayout {
                spacing: Kirigami.Units.smallSpacing
                Controls.ToolButton {
                    id: disclosure
                    visible: entry.header && root.showCells
                    icon.name: visible && entry.model.expanded ? "arrow-down" : "arrow-right"
                    icon.width: Kirigami.Units.iconSizes.small
                    icon.height: Kirigami.Units.iconSizes.small
                    Accessible.name: visible && entry.model.expanded
                                     ? i18n("Collapse %1", entry.title) : i18n("Expand %1", entry.title)
                    Controls.ToolTip.visible: hovered || visualFocus
                    Controls.ToolTip.text: Accessible.name
                    onClicked: root.cells.togglePage(entry.page)
                }
                Kirigami.Icon {
                    visible: !entry.header || !root.showCells
                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                    Layout.preferredHeight: Layout.preferredWidth
                    Layout.leftMargin: entry.header ? Kirigami.Units.smallSpacing : 0
                    source: entry.header ? "document-multiple"
                          : ["accessories-calculator", "office-chart-line", "document-edit",
                             "dblatex-symbolic", "insert-image"][entry.model.cellType] || "document-edit"
                }
                Controls.Label {
                    id: label
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: entry.text
                    font.weight: entry.header ? Font.DemiBold : Font.Normal
                }
                Controls.Label {
                    visible: entry.header
                    text: entry.cellCount
                    color: Kirigami.Theme.disabledTextColor
                    font: Kirigami.Theme.smallFont
                }
                Controls.ToolButton {
                    id: options
                    visible: entry.header || root.titles.length > 1
                    icon.name: entry.header ? "overflow-menu" : "go-next"
                    icon.width: Kirigami.Units.iconSizes.small
                    icon.height: Kirigami.Units.iconSizes.small
                    Accessible.name: entry.header ? i18n("Options for %1", entry.title) : i18n("Move cell to another page")
                    Controls.ToolTip.visible: hovered || visualFocus
                    Controls.ToolTip.text: Accessible.name
                    onClicked: {
                        if (entry.header) {
                            root.showPageMenu(options, entry.page)
                        } else {
                            root.menuPage = entry.page
                            root.moveId = root.cells.getCellMap(entry.model.sourceRow).cellId
                            moveMenu.popup(options, 0, height)
                        }
                    }
                }
            }
        }

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.largeSpacing * 2
            visible: root.showCells && root.count === 0 && root.titles.length === 1
                     && list.height > implicitHeight + Kirigami.Units.gridUnit * 5
            icon.name: "view-list-tree"
            text: i18n("No Cells")
            explanation: i18n("Add cells to this page to see them in the outline.")
        }
    }

    Kirigami.Separator { Layout.fillWidth: true }
    Controls.Button {
        Layout.fillWidth: true
        Layout.margins: Kirigami.Units.smallSpacing
        enabled: root.document !== null
        icon.name: "list-add"
        text: i18n("New Page")
        onClicked: root.document.addPage()
    }

    Controls.Menu {
        id: pageMenu
        Controls.MenuItem {
            text: i18n("Rename Page…")
            icon.name: "edit-rename"
            onTriggered: root.rename(root.menuPage)
        }
        Controls.MenuItem {
            text: i18n("Move Page Up")
            icon.name: "go-up"
            enabled: root.menuPage > 0
            onTriggered: root.document.movePage(root.menuPage, root.menuPage - 1)
        }
        Controls.MenuItem {
            text: i18n("Move Page Down")
            icon.name: "go-down"
            enabled: root.menuPage + 1 < root.titles.length
            onTriggered: root.document.movePage(root.menuPage, root.menuPage + 1)
        }
        Controls.MenuSeparator {}
        Controls.MenuItem {
            text: i18n("Delete Page…")
            icon.name: "edit-delete"
            enabled: root.titles.length > 1
            onTriggered: deleteDialog.open()
        }
    }
    Controls.Menu {
        id: moveMenu
        Instantiator {
            model: root.moveId.length > 0 ? root.titles : []
            delegate: Controls.MenuItem {
                required property int index
                required property string modelData
                text: modelData
                enabled: index !== root.menuPage
                onTriggered: root.document.moveCellToPage(root.cells.rowOfId(root.moveId), index)
            }
            onObjectAdded: (index, item) => moveMenu.insertItem(index, item)
            onObjectRemoved: (index, item) => moveMenu.removeItem(item)
        }
    }

    Controls.Dialog {
        id: renameDialog
        parent: Controls.Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: i18n("Rename Page")
        width: Math.min(Kirigami.Units.gridUnit * 22, parent ? parent.width : 0)
        standardButtons: Controls.Dialog.Save | Controls.Dialog.Cancel
        readonly property string name: nameField.text.trim().replace(/\s+/g, " ")
        readonly property bool duplicate: root.titles.some((s, i) => s === name && i !== root.menuPage)
        readonly property bool valid: name.length > 0 && !duplicate
        onOpened: {
            nameField.forceActiveFocus()
            nameField.selectAll()
        }
        onAccepted: if (root.document && valid) root.document.renamePage(root.menuPage, name)
        onValidChanged: if (visible) standardButton(Controls.Dialog.Save).enabled = valid
        onAboutToShow: standardButton(Controls.Dialog.Save).enabled = valid

        contentItem: ColumnLayout {
            Controls.TextField {
                id: nameField
                Layout.fillWidth: true
                Accessible.name: i18n("Page name")
                onAccepted: if (renameDialog.valid) renameDialog.accept()
            }
            Controls.Label {
                visible: renameDialog.duplicate
                text: i18n("A page with this name already exists.")
                color: Kirigami.Theme.negativeTextColor
                Layout.fillWidth: true
                wrapMode: Text.Wrap
            }
        }
    }
    Controls.Dialog {
        id: deleteDialog
        parent: Controls.Overlay.overlay
        anchors.centerIn: parent
        title: i18n("Delete Page")
        modal: true
        width: Math.min(Kirigami.Units.gridUnit * 22, parent ? parent.width : 0)
        standardButtons: Controls.Dialog.Yes | Controls.Dialog.Cancel
        onAboutToShow: standardButton(Controls.Dialog.Yes).text = i18n("Delete")
        onAccepted: if (root.document) root.document.removePage(root.menuPage)
        contentItem: ColumnLayout {
            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: i18n("Delete “%1” and all its cells?", root.titles[root.menuPage] || "")
            }
        }
    }
}
