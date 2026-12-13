import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

ColumnLayout {
    id: panel

    required property NotebookDocument document
    readonly property var sliders: document ? document.sliders : []
    property bool expanded: true
    spacing: Kirigami.Units.smallSpacing

    function editSlider(slider) {
        editor.editing = Boolean(slider)
        nameField.text = slider ? slider.name : ""
        minField.text = slider ? slider.minimum : "-5"
        maxField.text = slider ? slider.maximum : "5"
        stepField.text = slider ? slider.step : "0.1"
        valueField.text = slider ? slider.value : "1"
        speedField.value = slider ? slider.speed : 10
        errorLabel.text = ""
        editor.open()
        if (!slider) nameField.forceActiveFocus()
    }

    onDocumentChanged: {
        editor.close()
        expanded = true
    }

    RowLayout {
        Layout.fillWidth: true
        Controls.ToolButton {
            icon.name: panel.expanded ? "go-down" : "go-next"
            text: i18n("Sliders")
            display: Controls.AbstractButton.TextBesideIcon
            onClicked: panel.expanded = !panel.expanded
        }
        Controls.ToolButton {
            icon.name: "list-add"
            Accessible.name: i18n("Add Slider")
            Controls.ToolTip.visible: hovered || activeFocus
            Controls.ToolTip.text: Accessible.name
            onClicked: panel.editSlider(null)
        }
        Item { Layout.fillWidth: true }
        Controls.CheckBox {
            text: i18n("Auto-recalculate")
            checked: panel.document && panel.document.autoRecalculate
            onToggled: panel.document.autoRecalculate = checked
            Controls.ToolTip.visible: hovered || activeFocus
            Controls.ToolTip.text: i18n("Rerun dependent cells already evaluated in this session when a slider moves.")
        }
    }

    Controls.ScrollView {
        id: scroll
        visible: panel.expanded
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(rows.implicitHeight, Kirigami.Units.gridUnit * 8)
        contentWidth: availableWidth
        contentHeight: rows.implicitHeight
        clip: true

        Column {
            id: rows
            width: Math.max(0, scroll.availableWidth - Kirigami.Units.gridUnit)
            Repeater {
                // A stable count keeps the active thumb and timer alive during drags.
                model: panel.sliders.length
                delegate: RowLayout {
                    id: row
                    required property int index
                    readonly property var config: panel.sliders[index] || ({name: "", minimum: 0, maximum: 1, step: 1, value: 0, speed: 10})
                    readonly property string variable: config.name
                    width: rows.width
                    onVariableChanged: playback.stop()
                    Connections {
                        target: panel
                        function onDocumentChanged() { playback.stop() }
                        function onExpandedChanged() { playback.stop() }
                    }
                    Timer {
                        id: playback
                        interval: Math.round(1000 / row.config.speed)
                        repeat: true
                        onTriggered: {
                            const s = row.config
                            panel.document.setSliderValue(s.name, s.value >= s.maximum ? s.minimum : s.value + s.step)
                        }
                    }
                    Controls.ToolButton {
                        icon.name: playback.running ? "media-playback-pause" : "media-playback-start"
                        Accessible.name: playback.running ? i18n("Pause %1", row.variable) : i18n("Play %1", row.variable)
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: Accessible.name
                        onClicked: playback.running = !playback.running
                    }
                    Controls.Label {
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 5
                        text: i18n("%1 = %2", row.variable, String(row.config.value))
                        elide: Text.ElideMiddle
                        font.bold: true
                    }
                    Controls.Slider {
                        Layout.fillWidth: true
                        Layout.minimumWidth: Kirigami.Units.gridUnit * 3
                        Accessible.name: row.variable
                        from: row.config.minimum
                        to: row.config.maximum
                        stepSize: row.config.step
                        snapMode: Controls.Slider.SnapAlways
                        value: row.config.value
                        onMoved: {
                            playback.stop()
                            panel.document.setSliderValue(row.variable, value)
                        }
                        Controls.ToolTip.visible: pressed
                        Controls.ToolTip.text: String(row.config.value)
                    }
                    Controls.ToolButton {
                        icon.name: "configure"
                        Accessible.name: i18n("Edit slider %1", row.variable)
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: Accessible.name
                        onClicked: {
                            playback.stop()
                            panel.editSlider(row.config)
                        }
                    }
                    Controls.ToolButton {
                        icon.name: "edit-delete"
                        Accessible.name: i18n("Remove slider %1", row.variable)
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: Accessible.name
                        onClicked: panel.document.removeSlider(row.variable)
                    }
                }
            }
        }
    }

    Controls.Dialog {
        id: editor
        property bool editing: false
        title: editing ? i18n("Edit Slider") : i18n("Add Slider")
        parent: Controls.Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(Kirigami.Units.gridUnit * 23, parent ? parent.width : 420)

        function number(text) {
            const value = text.trim().replace(",", ".")
            return /^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/.test(value) ? Number(value) : NaN
        }
        function save() {
            const name = nameField.text.trim()
            if (!editing && panel.sliders.some(s => s.name === name)) {
                errorLabel.text = i18n("A slider for %1 already exists.", name)
                return
            }
            const low = number(minField.text)
            const high = number(maxField.text)
            const step = number(stepField.text)
            const value = number(valueField.text)
            if (!(low < high && step > 0 && step <= high - low && value >= low && value <= high)) {
                errorLabel.text = i18n("Choose a value within the range and a positive step no larger than the range.")
                return
            }
            if (!panel.document.configureSlider(name, low, high, step, value, speedField.value)) {
                errorLabel.text = i18n("Check the range and use a variable name starting with a letter, such as a or scale.")
                return
            }
            panel.expanded = true
            accept()
        }
        contentItem: ColumnLayout {
            Controls.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: i18n("Use a variable in Math cells or inside ${…} in plots. Run the cells once to enable live updates.")
            }
            GridLayout {
                columns: 2
                Controls.Label { text: i18n("Variable") }
                Controls.TextField {
                    id: nameField
                    Layout.fillWidth: true
                    readOnly: editor.editing
                    Accessible.name: i18n("Variable")
                    placeholderText: i18n("e.g. a")
                    maximumLength: 64
                }
                Controls.Label { text: i18n("Minimum") }
                Controls.TextField { id: minField; Layout.fillWidth: true; Accessible.name: i18n("Minimum") }
                Controls.Label { text: i18n("Maximum") }
                Controls.TextField { id: maxField; Layout.fillWidth: true; Accessible.name: i18n("Maximum") }
                Controls.Label { text: i18n("Step") }
                Controls.TextField { id: stepField; Layout.fillWidth: true; Accessible.name: i18n("Step") }
                Controls.Label { text: i18n("Value") }
                Controls.TextField { id: valueField; Layout.fillWidth: true; Accessible.name: i18n("Value") }
                Controls.Label { text: i18n("Steps per second") }
                Controls.SpinBox {
                    id: speedField
                    from: 1
                    to: 30
                    editable: true
                    Accessible.name: i18n("Steps per second")
                }
            }
            Controls.Label {
                id: errorLabel
                Layout.fillWidth: true
                visible: text.length > 0
                color: Kirigami.Theme.negativeTextColor
                wrapMode: Text.WordWrap
            }
        }
        footer: Controls.DialogButtonBox {
            standardButtons: Controls.DialogButtonBox.Cancel
            Controls.Button {
                text: editor.editing ? i18n("Save") : i18n("Add")
                Controls.DialogButtonBox.buttonRole: Controls.DialogButtonBox.ActionRole
                onClicked: editor.save()
            }
        }
    }
}
