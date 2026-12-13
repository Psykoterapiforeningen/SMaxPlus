import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

ColumnLayout {
    id: root

    property NotebookDocument document: null
    property string renamingPageId: ""

    readonly property alias count: outlineList.count

    signal selectCell(int row)
    signal selectPageCell(string pageId, int row)

    function beginRename(pageId) {
        root.renamingPageId = pageId
    }

    function commitRename(pageId, title) {
        if (root.document) {
            root.document.renamePageById(pageId, title)
        }
        root.renamingPageId = ""
    }

    function cancelRename() {
        root.renamingPageId = ""
    }

    spacing: 0

    ListView {
        id: outlineList
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        model: root.document ? root.document.outline : null
        Controls.ScrollBar.vertical: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }

        delegate: Controls.ItemDelegate {
            id: outlineDelegate

            required property bool isPage
            required property string pageId
            required property int pageIndex
            required property string pageTitle
            required property bool pageActive
            required property bool pageCollapsed
            required property int pageCellCount
            required property string cellId
            required property int cellRow
            required property int cellType
            required property string cellSummary

            width: ListView.view.width
            text: ""
            leftPadding: outlineDelegate.isPage ? Kirigami.Units.smallSpacing : Kirigami.Units.gridUnit * 1.5
            rightPadding: Kirigami.Units.smallSpacing
            onClicked: {
                if (outlineDelegate.isPage) {
                    if (root.document) {
                        root.document.setActivePageById(outlineDelegate.pageId)
                    }
                } else {
                    root.selectPageCell(outlineDelegate.pageId, outlineDelegate.cellRow)
                    if (root.document && outlineDelegate.pageId === root.document.activePageId) {
                        root.selectCell(outlineDelegate.cellRow)
                    }
                }
            }

            contentItem: RowLayout {
                spacing: Kirigami.Units.smallSpacing

                Controls.ToolButton {
                    visible: outlineDelegate.isPage
                    icon.name: outlineDelegate.pageCollapsed ? "go-next" : "go-down"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: outlineDelegate.pageCollapsed
                                     ? i18n("Expand page %1", outlineDelegate.pageTitle)
                                     : i18n("Collapse page %1", outlineDelegate.pageTitle)
                    onClicked: {
                        if (root.document) {
                            root.document.togglePageOutlineCollapsed(outlineDelegate.pageId)
                        }
                    }
                }

                Kirigami.Icon {
                    visible: outlineDelegate.isPage
                    source: "page-simple"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                }

                Kirigami.Icon {
                    visible: !outlineDelegate.isPage
                    source: outlineDelegate.cellType === 0
                            ? "accessories-calculator"
                            : (outlineDelegate.cellType === 1
                               ? "office-chart-line"
                               : (outlineDelegate.cellType === 3
                                  ? "dblatex-symbolic"
                                  : (outlineDelegate.cellType === 4
                                     ? "insert-image"
                                     : (outlineDelegate.cellType === 5 ? "code-context" : "document-edit"))))
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                }

                Controls.Label {
                    visible: outlineDelegate.isPage && root.renamingPageId !== outlineDelegate.pageId
                    Layout.fillWidth: true
                    text: outlineDelegate.pageTitle
                    font.bold: outlineDelegate.pageActive
                    elide: Text.ElideRight
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton
                        onClicked: {
                            if (root.document) {
                                root.document.setActivePageById(outlineDelegate.pageId)
                            }
                        }
                        onDoubleClicked: root.beginRename(outlineDelegate.pageId)
                    }
                }

                Controls.TextField {
                    visible: outlineDelegate.isPage && root.renamingPageId === outlineDelegate.pageId
                    Layout.fillWidth: true
                    text: outlineDelegate.pageTitle
                    onAccepted: root.commitRename(outlineDelegate.pageId, text)
                    onEditingFinished: {
                        if (root.renamingPageId === outlineDelegate.pageId) {
                            root.commitRename(outlineDelegate.pageId, text)
                        }
                    }
                    Keys.onEscapePressed: root.cancelRename()
                    onVisibleChanged: {
                        if (visible) {
                            text = outlineDelegate.pageTitle
                            forceActiveFocus()
                            selectAll()
                        }
                    }
                }

                Controls.Label {
                    visible: !outlineDelegate.isPage
                    Layout.fillWidth: true
                    text: (outlineDelegate.cellRow + 1) + ". " + outlineDelegate.cellSummary
                    elide: Text.ElideRight
                }

                Controls.Label {
                    visible: outlineDelegate.isPage
                    text: outlineDelegate.pageCellCount
                    color: Kirigami.Theme.disabledTextColor
                    font: Kirigami.Theme.smallFont
                }

                Controls.ToolButton {
                    visible: outlineDelegate.isPage
                    icon.name: "overflow-menu"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: i18n("Page actions")
                    onClicked: pageMenu.popup()
                }
            }

            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: {
                    if (outlineDelegate.isPage) {
                        pageMenu.popup()
                    } else if (root.document && root.document.pageCount > 1) {
                        cellMenu.popup()
                    }
                }
            }

            DropArea {
                anchors.fill: parent
                keys: ["smax-outline-cell"]
                onDropped: (drop) => {
                    if (drop.source && drop.source.cellId && root.document) {
                        root.document.moveCellToPage(drop.source.cellId, outlineDelegate.pageId, -1)
                        drop.accept()
                    }
                }
            }

            Controls.Menu {
                id: pageMenu
                Controls.MenuItem {
                    text: i18n("Rename Page")
                    icon.name: "edit-rename"
                    onTriggered: root.beginRename(outlineDelegate.pageId)
                }
                Controls.MenuItem {
                    text: i18n("Duplicate Page")
                    icon.name: "edit-copy"
                    onTriggered: {
                        if (root.document) {
                            root.document.duplicatePage(outlineDelegate.pageIndex)
                        }
                    }
                }
                Controls.MenuItem {
                    text: i18n("Move Page Up")
                    icon.name: "go-up"
                    enabled: outlineDelegate.pageIndex > 0
                    onTriggered: {
                        if (root.document) {
                            root.document.movePageUp(outlineDelegate.pageIndex)
                        }
                    }
                }
                Controls.MenuItem {
                    text: i18n("Move Page Down")
                    icon.name: "go-down"
                    enabled: root.document && outlineDelegate.pageIndex + 1 < root.document.pageCount
                    onTriggered: {
                        if (root.document) {
                            root.document.movePageDown(outlineDelegate.pageIndex)
                        }
                    }
                }
                Controls.MenuSeparator {}
                Controls.MenuItem {
                    text: i18n("Delete Page")
                    icon.name: "edit-delete"
                    enabled: root.document && root.document.pageCount > 1
                    onTriggered: {
                        if (root.document) {
                            root.document.removePage(outlineDelegate.pageIndex)
                        }
                    }
                }
            }

            Controls.Menu {
                id: cellMenu
                enabled: root.document && root.document.pageCount > 1
                Controls.Menu {
                    title: i18n("Move to Page")
                    enabled: root.document && root.document.pageCount > 1
                    Repeater {
                        model: root.document ? root.document.pages : null
                        delegate: Controls.MenuItem {
                            required property string pageId
                            required property string pageTitle
                            visible: pageId !== outlineDelegate.pageId
                            text: pageTitle
                            height: visible ? implicitHeight : 0
                            onTriggered: {
                                if (root.document) {
                                    root.document.moveCellToPage(outlineDelegate.cellId, pageId, -1)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Kirigami.Separator {
        Layout.fillWidth: true
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.margins: Kirigami.Units.smallSpacing
        Controls.Button {
            Layout.fillWidth: true
            text: i18n("New Page")
            icon.name: "list-add"
            enabled: root.document !== null
            onClicked: {
                if (root.document) {
                    root.document.addPage()
                }
            }
        }
    }
}
