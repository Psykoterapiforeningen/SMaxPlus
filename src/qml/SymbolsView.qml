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
    contentWidth: -1
    Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff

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
                    id: varItem
                    required property var modelData
                    Layout.fillWidth: true
                    onClicked: root.insertSymbol(modelData.name)
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.smallSpacing
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Controls.Label {
                                text: varItem.modelData.name
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                font.bold: true
                                color: Kirigami.Theme.highlightColor
                            }
                            Controls.Label {
                                text: varItem.modelData.value
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                color: Kirigami.Theme.textColor
                            }
                        }
                        Controls.ToolButton {
                            implicitWidth: 24
                            implicitHeight: 24
                            padding: 0
                            icon.name: "help-contents"
                            icon.width: 14
                            icon.height: 14
                            display: Controls.AbstractButton.IconOnly
                            flat: true
                            Accessible.name: Controls.ToolTip.text
                            Controls.ToolTip.visible: hovered || activeFocus
                            Controls.ToolTip.text: i18n("Inspect in Reference panel")
                            onClicked: Workspace.openReference(varItem.modelData.name, true)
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
                    id: fnItem
                    required property var modelData
                    Layout.fillWidth: true
                    onClicked: root.insertSymbol(modelData.name)
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.smallSpacing
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Controls.Label {
                                text: fnItem.modelData.name
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                font.bold: true
                                color: Kirigami.Theme.positiveTextColor
                            }
                            Controls.Label {
                                text: fnItem.modelData.definition
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }
                        Controls.ToolButton {
                            implicitWidth: 24
                            implicitHeight: 24
                            padding: 0
                            icon.name: "help-contents"
                            icon.width: 14
                            icon.height: 14
                            display: Controls.AbstractButton.IconOnly
                            flat: true
                            Accessible.name: Controls.ToolTip.text
                            Controls.ToolTip.visible: hovered || activeFocus
                            Controls.ToolTip.text: i18n("Inspect in Reference panel")
                            onClicked: {
                                const raw = fnItem.modelData.name || ""
                                const openIdx = raw.indexOf("(")
                                const baseName = openIdx > 0 ? raw.substring(0, openIdx).trim() : raw
                                Workspace.openReference(baseName, true)
                            }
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
                    text: i18n("Shared Symbols")
                }
                Controls.Label {
                    text: root.document ? String(root.document.sharedSymbols.length) : "0"
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
            }

            Controls.Label {
                visible: !root.document || root.document.sharedSymbols.length === 0
                text: i18n("No shared symbols yet. Assign a global in a Lua cell or evaluate a Math assignment.")
                wrapMode: Text.WordWrap
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
                Layout.fillWidth: true
            }

            Repeater {
                model: root.document ? root.document.sharedSymbols : []
                delegate: Controls.ItemDelegate {
                    id: sharedItem
                    required property var modelData
                    Layout.fillWidth: true
                    onClicked: root.insertSymbol(modelData.isFunction
                                                 ? "${" + modelData.name + "()}"
                                                 : "${" + modelData.name + "}")
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.smallSpacing
                        Controls.Label {
                            text: sharedItem.modelData.name
                            font.family: Kirigami.Theme.fixedWidthFont.family
                            font.bold: true
                            color: Kirigami.Theme.highlightColor
                        }
                        Controls.Label {
                            Layout.fillWidth: true
                            text: "= " + String(sharedItem.modelData.value).replace(/\s*\n\s*/g, " ")
                            font.family: Kirigami.Theme.fixedWidthFont.family
                            font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                            elide: Text.ElideRight
                            maximumLineCount: 1
                            color: Kirigami.Theme.textColor
                        }
                        Rectangle {
                            implicitWidth: sharedOrigin.implicitWidth + 8
                            implicitHeight: sharedOrigin.implicitHeight + 2
                            radius: 3
                            color: Qt.rgba((sharedItem.modelData.origin === "lua"
                                            ? Kirigami.Theme.positiveTextColor
                                            : Kirigami.Theme.neutralTextColor).r,
                                           (sharedItem.modelData.origin === "lua"
                                            ? Kirigami.Theme.positiveTextColor
                                            : Kirigami.Theme.neutralTextColor).g,
                                           (sharedItem.modelData.origin === "lua"
                                            ? Kirigami.Theme.positiveTextColor
                                            : Kirigami.Theme.neutralTextColor).b,
                                           0.16)
                            Controls.Label {
                                id: sharedOrigin
                                anchors.centerIn: parent
                                text: sharedItem.modelData.origin || ""
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                font.pointSize: Math.max(8, Kirigami.Theme.smallFont.pointSize - 1)
                                color: sharedItem.modelData.origin === "lua"
                                       ? Kirigami.Theme.positiveTextColor
                                       : Kirigami.Theme.neutralTextColor
                            }
                        }
                    }
                }
            }
        }
    }
}
