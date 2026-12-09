import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.syntaxhighlighting as SyntaxHighlighting
import dk.insanitysmp.smaxplus 1.0

Kirigami.Dialog {
    id: dialog

    property NotebookDocument document: null

    title: i18n("Notebook Settings")
    standardButtons: Kirigami.Dialog.Save | Kirigami.Dialog.Cancel
    preferredWidth: Kirigami.Units.gridUnit * 34
    padding: Kirigami.Units.largeSpacing

    onAboutToShow: {
        if (document) {
            titleField.text = document.title
            preambleEditor.text = document.latexPreamble
        } else {
            titleField.text = ""
            preambleEditor.text = ""
        }
    }

    onAccepted: {
        if (!document) return
        const trimmedTitle = titleField.text.trim()
        if (trimmedTitle.length > 0 && trimmedTitle !== document.title) {
            document.title = trimmedTitle
        }
        if (preambleEditor.text !== document.latexPreamble) {
            document.latexPreamble = preambleEditor.text
        }
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Kirigami.FormLayout {
            Layout.fillWidth: true

            Controls.TextField {
                id: titleField
                Kirigami.FormData.label: i18n("Notebook title:")
                Layout.fillWidth: true
                placeholderText: i18n("Untitled Notebook")
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Controls.Label {
                text: i18n("Custom LaTeX Preamble")
                font.bold: true
            }

            Controls.Label {
                Layout.fillWidth: true
                text: i18n("Optional \\usepackage or \\newcommand lines saved with this notebook and used when compiling LaTeX cells (amsmath, amssymb, mathtools, and xcolor are already loaded).")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
                wrapMode: Text.WordWrap
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Kirigami.Units.gridUnit * 10
                radius: Kirigami.Units.cornerRadius
                color: Kirigami.Theme.alternateBackgroundColor
                border.width: preambleEditor.activeFocus ? 2 : 1
                border.color: preambleEditor.activeFocus ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor

                Controls.ScrollView {
                    anchors.fill: parent
                    clip: true

                    Controls.TextArea {
                        id: preambleEditor
                        wrapMode: TextEdit.Wrap
                        selectByMouse: true
                        font.family: Kirigami.Theme.fixedWidthFont.family
                        font.pointSize: AppSettings.editorFontSize
                        background: null
                        padding: Kirigami.Units.smallSpacing
                        placeholderText: i18n("% Example:\n% \\usepackage{physics}\n% \\newcommand{\\R}{\\mathbb{R}}")

                        SyntaxHighlighting.SyntaxHighlighter {
                            textEdit: preambleEditor
                            definition: "LaTeX"
                        }
                    }
                }
            }
        }
    }
}
