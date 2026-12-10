import QtQuick
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

ListView {
    id: root

    property NotebookDocument document: null

    signal selectCell(int row)

    clip: true
    model: root.document ? root.document.cells : null
    Controls.ScrollBar.vertical: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }

    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: parent.width - Kirigami.Units.largeSpacing * 2
        visible: root.count === 0
        icon.name: "view-list-tree"
        text: i18n("No Cells")
        explanation: i18n("Cells in the active notebook appear here for quick navigation.")
    }

    delegate: Controls.ItemDelegate {
        required property int index
        required property int cellType
        required property string cellSummary

        width: ListView.view.width
        text: (index + 1) + ". " + cellSummary
        icon.name: cellType === 0
                   ? "accessories-calculator"
                   : (cellType === 1
                      ? "office-chart-line"
                      : (cellType === 3
                         ? "dblatex-symbolic"
                         : (cellType === 4 ? "insert-image" : "document-edit")))
        onClicked: root.selectCell(index)
    }
}
