import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Controls.ScrollView {
    id: root

    property NotebookDocument document: null

    signal insertSymbol(string symbolText)

    clip: true
    contentWidth: availableWidth

    ColumnLayout {
        width: root.availableWidth
        spacing: Kirigami.Units.mediumSpacing

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.smallSpacing

            RowLayout {
                Layout.fillWidth: true
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 4
                    text: i18n("Variables")
                }
                Controls.Label {
                    text: root.document ? String(root.document.variables.length) : "0"
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
            }

            Controls.Label {
                visible: !root.document || root.document.variables.length === 0
                text: i18n("No variables defined in this Maxima session yet. Try x : 42.")
                wrapMode: Text.WordWrap
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
                Layout.fillWidth: true
            }

            Repeater {
                model: root.document ? root.document.variables : []
                delegate: Controls.ItemDelegate {
                    required property var modelData
                    Layout.fillWidth: true
                    onClicked: root.insertSymbol(modelData.name)
                    contentItem: ColumnLayout {
                        spacing: 2
                        Controls.Label {
                            text: modelData.name
                            font.family: Kirigami.Theme.fixedWidthFont.family
                            font.bold: true
                            color: Kirigami.Theme.highlightColor
                        }
                        Controls.Label {
                            text: modelData.value
                            font.family: Kirigami.Theme.fixedWidthFont.family
                            font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                            color: Kirigami.Theme.textColor
                        }
                    }
                }
            }

            Kirigami.Separator { Layout.fillWidth: true }

            RowLayout {
                Layout.fillWidth: true
                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 4
                    text: i18n("Functions")
                }
                Controls.Label {
                    text: root.document ? String(root.document.functions.length) : "0"
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
            }

            Controls.Label {
                visible: !root.document || root.document.functions.length === 0
                text: i18n("No user functions defined yet. Try f(x) := x^2 + 1.")
                wrapMode: Text.WordWrap
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
                Layout.fillWidth: true
            }

            Repeater {
                model: root.document ? root.document.functions : []
                delegate: Controls.ItemDelegate {
                    required property var modelData
                    Layout.fillWidth: true
                    onClicked: root.insertSymbol(modelData.name)
                    contentItem: ColumnLayout {
                        spacing: 2
                        Controls.Label {
                            text: modelData.name
                            font.family: Kirigami.Theme.fixedWidthFont.family
                            font.bold: true
                            color: Kirigami.Theme.positiveTextColor
                        }
                        Controls.Label {
                            text: modelData.definition
                            font.family: Kirigami.Theme.fixedWidthFont.family
                            font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                }
            }
        }
    }
}
