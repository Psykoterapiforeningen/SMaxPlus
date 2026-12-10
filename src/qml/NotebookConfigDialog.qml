import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.syntaxhighlighting as SyntaxHighlighting
import dk.insanitysmp.smaxplus 1.0
import "EditorFocus.js" as EditorFocus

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
            math2dAsLatexCheck.checked = document.exportMath2dAsLatex
            pdfCellFramesCheck.checked = document.exportPdfCellFrames
            texNumberedHeadingsCheck.checked = document.exportTexNumberedHeadings
        } else {
            titleField.text = ""
            preambleEditor.text = ""
            math2dAsLatexCheck.checked = true
            pdfCellFramesCheck.checked = false
            texNumberedHeadingsCheck.checked = true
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
        if (math2dAsLatexCheck.checked !== document.exportMath2dAsLatex) {
            document.exportMath2dAsLatex = math2dAsLatexCheck.checked
        }
        if (pdfCellFramesCheck.checked !== document.exportPdfCellFrames) {
            document.exportPdfCellFrames = pdfCellFramesCheck.checked
        }
        if (texNumberedHeadingsCheck.checked !== document.exportTexNumberedHeadings) {
            document.exportTexNumberedHeadings = texNumberedHeadingsCheck.checked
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
                text: i18n("PDF & TeX Export")
                font.bold: true
            }

            Controls.Label {
                Layout.fillWidth: true
                text: i18n("Math cells export using each cell's selected output format (2D Math, 2D Text, Linear, LaTeX, or Maxima) so exports read like a finished document.")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
                wrapMode: Text.WordWrap
            }

            Controls.CheckBox {
                id: math2dAsLatexCheck
                Layout.fillWidth: true
                text: i18n("Export 2D Math results as LaTeX instead of graphics")
            }

            Controls.CheckBox {
                id: texNumberedHeadingsCheck
                Layout.fillWidth: true
                text: i18n("Use numbered section headings when converting notes to TeX")
            }

            Controls.CheckBox {
                id: pdfCellFramesCheck
                Layout.fillWidth: true
                text: i18n("Include notebook cell frames and execution badges in PDF")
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
                        Accessible.name: i18n("Custom LaTeX Preamble")
                        Keys.onPressed: (event) => EditorFocus.move(preambleEditor, event, true)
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
