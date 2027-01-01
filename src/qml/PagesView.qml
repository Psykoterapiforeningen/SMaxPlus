import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

ColumnLayout {
    id: root

    property NotebookDocument document: null
    property string renamingPageId: ""

    signal selectPage(string pageId)

    function canDeletePage(pageIndex) {
        return root.document !== null && root.document.pageCount > 1
                && pageIndex >= 0 && pageIndex < root.document.pageCount
    }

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
        id: pagesList
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        spacing: 1
        model: root.document ? root.document.pages : null
        Controls.ScrollBar.vertical: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }

        delegate: Controls.ItemDelegate {
            id: pageDelegate

            required property int index
            required property string pageId
            required property string pageTitle
            required property int cellCount
            required property bool isActive
            required property int pageIndex

            width: ListView.view.width
            text: ""
            leftPadding: Kirigami.Units.smallSpacing
            rightPadding: Kirigami.Units.smallSpacing
            onClicked: {
                if (root.document && root.renamingPageId !== pageDelegate.pageId) {
                    root.document.setActivePageIndex(pageDelegate.index)
                    root.selectPage(pageDelegate.pageId)
                }
            }

            contentItem: RowLayout {
                spacing: Kirigami.Units.smallSpacing

                Item {
                    id: pageDragHandle
                    implicitWidth: Kirigami.Units.iconSizes.smallMedium + Kirigami.Units.smallSpacing
                    implicitHeight: Kirigami.Units.iconSizes.smallMedium + Kirigami.Units.smallSpacing
                    property int targetRow: -1

                    Accessible.role: Accessible.Button
                    Accessible.name: i18n("Drag to reorder page")

                    function updateTarget() {
                        const pos = pageDragHandle.mapToItem(pagesList.contentItem, dragArea.mouseX, dragArea.mouseY)
                        let row = pagesList.indexAt(pagesList.width / 2, pos.y)
                        if (row < 0) {
                            row = pagesList.indexAt(pagesList.width / 2, pos.y + pagesList.spacing + 1)
                        }
                        if (row < 0) {
                            row = pos.y < 0 ? 0 : pagesList.count - 1
                        }
                        pageDragHandle.targetRow = row
                        const item = pagesList.itemAtIndex(row)
                        if (item) {
                            dropIndicator.y = (row > pageDelegate.index ? item.y + item.height : item.y)
                                              - dropIndicator.height / 2
                            dropIndicator.width = pagesList.width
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
                        id: dropIndicator
                        parent: pagesList.contentItem
                        visible: dragArea.pressed && pageDragHandle.targetRow >= 0
                                 && pageDragHandle.targetRow !== pageDelegate.index
                        height: Math.max(2, Kirigami.Units.smallSpacing / 2)
                        radius: height / 2
                        color: Kirigami.Theme.highlightColor
                        z: 1000
                    }

                    MouseArea {
                        id: dragArea
                        anchors.fill: parent
                        preventStealing: true
                        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                        onPressed: pageDragHandle.targetRow = -1
                        onPositionChanged: if (pressed) pageDragHandle.updateTarget()
                        onReleased: {
                            const target = pageDragHandle.targetRow
                            pageDragHandle.targetRow = -1
                            if (root.document && target >= 0 && target !== pageDelegate.index) {
                                root.document.movePage(pageDelegate.index, target)
                            }
                        }
                        onCanceled: pageDragHandle.targetRow = -1
                    }
                }

                Rectangle {
                    implicitWidth: 3
                    Layout.fillHeight: true
                    radius: 1.5
                    visible: pageDelegate.isActive
                    color: Kirigami.Theme.highlightColor
                }

                Kirigami.Icon {
                    source: "page-simple"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                }

                Controls.Label {
                    visible: root.renamingPageId !== pageDelegate.pageId
                    Layout.fillWidth: true
                    text: pageDelegate.pageTitle
                    font.bold: pageDelegate.isActive
                    elide: Text.ElideRight
                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton
                        onClicked: {
                            if (root.document) {
                                root.document.setActivePageIndex(pageDelegate.index)
                                root.selectPage(pageDelegate.pageId)
                            }
                        }
                        onDoubleClicked: root.beginRename(pageDelegate.pageId)
                    }
                }

                Controls.TextField {
                    visible: root.renamingPageId === pageDelegate.pageId
                    Layout.fillWidth: true
                    text: pageDelegate.pageTitle
                    onAccepted: root.commitRename(pageDelegate.pageId, text)
                    onEditingFinished: {
                        if (root.renamingPageId === pageDelegate.pageId) {
                            root.commitRename(pageDelegate.pageId, text)
                        }
                    }
                    Keys.onEscapePressed: root.cancelRename()
                    onVisibleChanged: {
                        if (visible) {
                            text = pageDelegate.pageTitle
                            forceActiveFocus()
                            selectAll()
                        }
                    }
                }

                Controls.Label {
                    text: pageDelegate.cellCount
                    color: Kirigami.Theme.disabledTextColor
                    font: Kirigami.Theme.smallFont
                }

                Controls.ToolButton {
                    icon.name: "overflow-menu"
                    display: Controls.AbstractButton.IconOnly
                    Accessible.name: i18n("Page actions")
                    onClicked: pageMenu.popup()
                }
            }

            TapHandler {
                acceptedButtons: Qt.RightButton
                onTapped: pageMenu.popup()
            }

            Controls.Menu {
                id: pageMenu
                Controls.MenuItem {
                    text: i18n("Rename Page")
                    icon.name: "edit-rename"
                    onTriggered: root.beginRename(pageDelegate.pageId)
                }
                Controls.MenuItem {
                    text: i18n("Duplicate Page")
                    icon.name: "edit-copy"
                    onTriggered: {
                        if (root.document) {
                            root.document.duplicatePage(pageDelegate.index)
                        }
                    }
                }
                Controls.MenuItem {
                    text: i18n("Move Page Up")
                    icon.name: "go-up"
                    enabled: pageDelegate.index > 0
                    onTriggered: {
                        if (root.document) {
                            root.document.movePageUp(pageDelegate.index)
                        }
                    }
                }
                Controls.MenuItem {
                    text: i18n("Move Page Down")
                    icon.name: "go-down"
                    enabled: root.document && pageDelegate.index + 1 < root.document.pageCount
                    onTriggered: {
                        if (root.document) {
                            root.document.movePageDown(pageDelegate.index)
                        }
                    }
                }
                Controls.MenuSeparator {}
                Controls.MenuItem {
                    text: i18n("Delete Page")
                    icon.name: "edit-delete"
                    enabled: root.canDeletePage(pageDelegate.index)
                    onTriggered: {
                        if (root.document) {
                            root.document.removePage(pageDelegate.index)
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
