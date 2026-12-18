import QtQuick
import QtQuick.Controls as Controls

Controls.ToolButton {
    property string tooltipText: ""

    display: Controls.AbstractButton.IconOnly
    Accessible.name: tooltipText
    Controls.ToolTip.visible: tooltipText.length > 0 && (hovered || activeFocus)
    Controls.ToolTip.text: tooltipText
}
