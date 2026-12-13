import QtQuick
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Controls.ToolButton {
    id: root

    property NotebookDocument document: null
    property string cellId: ""

    visible: document !== null && document.pageCount > 1
    icon.name: "go-next-view-page"
    display: Controls.AbstractButton.IconOnly
    Accessible.name: i18n("Move cell to another page")

    Controls.ToolTip.visible: hovered
    Controls.ToolTip.text: i18n("Move cell to another page")

    onClicked: menu.popup()

    Controls.Menu {
        id: menu
        Repeater {
            model: root.document ? root.document.pages : null
            delegate: Controls.MenuItem {
                required property string pageId
                required property string pageTitle
                visible: root.document !== null && pageId !== root.document.activePageId
                height: visible ? implicitHeight : 0
                text: pageTitle
                onTriggered: {
                    if (root.document) {
                        root.document.moveCellToPage(root.cellId, pageId, -1)
                    }
                }
            }
        }
    }
}
