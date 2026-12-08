import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.syntaxhighlighting as SyntaxHighlighting
import dk.insanitysmp.smaxplus 1.0

Kirigami.AbstractCard {
    id: card

    required property NotebookDocument document
    required property int cellRow
    required property string cellId
    required property string cellInput
    required property int executionCount
    required property bool cellBusy
    required property string outputLatex
    required property string outputLinear
    required property string output2D
    required property string errorMessage
    required property string outputViewMode
    required property string capturedPlotScript
    required property string capturedPlotSvgPath
    required property string capturedPlotError
    required property int capturedPlotRevision
    property bool isActive: false

    signal focusedEditorChanged(var editorItem)
    signal requestExportPlot(int row, string format)

    showClickFeedback: false

    // Subtle Breeze left accent rail
    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 3
        radius: 1.5
        color: {
            if (card.errorMessage.length > 0) return Kirigami.Theme.negativeTextColor
            if (card.cellBusy) return Kirigami.Theme.neutralTextColor
            if (card.isActive || mathEditor.activeFocus) return Kirigami.Theme.highlightColor
            return "transparent"
        }
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        // Cell header bar
        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Controls.Label {
                text: card.executionCount > 0 ? ("[%i" + card.executionCount + "]") : "[  ]"
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.bold: true
                color: card.executionCount > 0 ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor
            }

            Controls.Label {
                text: i18n("Maxima")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }

            Controls.BusyIndicator {
                visible: card.cellBusy
                running: card.cellBusy
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
            }

            Item { Layout.fillWidth: true }

            Controls.ToolButton {
                icon.name: "media-playback-start"
                text: i18n("Evaluate")
                display: Controls.AbstractButton.TextBesideIcon
                enabled: !card.cellBusy && AppSettings.maximaAvailable
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Evaluate cell (Shift+Enter)")
                onClicked: card.document.evaluateCell(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "go-up"
                display: Controls.AbstractButton.IconOnly
                enabled: card.cellRow > 0
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Move cell up")
                onClicked: card.document.moveCellUp(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "go-down"
                display: Controls.AbstractButton.IconOnly
                enabled: card.document && card.cellRow + 1 < card.document.cells.count
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Move cell down")
                onClicked: card.document.moveCellDown(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "list-add"
                display: Controls.AbstractButton.IconOnly
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Insert Math cell below")
                onClicked: card.document.addMathCell(card.cellRow + 1)
            }

            Controls.ToolButton {
                icon.name: "edit-delete"
                display: Controls.AbstractButton.IconOnly
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Delete cell")
                onClicked: card.document.removeCell(card.cellRow)
            }
        }

        // Syntax-highlighted Maxima input editor
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Math.max(Kirigami.Units.gridUnit * 2.6, mathEditor.implicitHeight + Kirigami.Units.smallSpacing)
            radius: Kirigami.Units.cornerRadius
            color: Kirigami.Theme.alternateBackgroundColor
            border.width: mathEditor.activeFocus ? 2 : 1
            border.color: mathEditor.activeFocus ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor

            Controls.TextArea {
                id: mathEditor
                anchors.fill: parent
                text: card.cellInput
                placeholderText: i18n("Enter Maxima expression… (Shift+Enter to evaluate)")
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: AppSettings.editorFontSize
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                background: null
                padding: Kirigami.Units.smallSpacing

                onTextChanged: {
                    if (text !== card.cellInput && card.document) {
                        card.document.cells.updateInput(card.cellRow, text)
                    }
                }

                onActiveFocusChanged: {
                    if (activeFocus) {
                        card.focusedEditorChanged(mathEditor)
                    }
                }

                Keys.onPressed: (event) => {
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                        && (event.modifiers & Qt.ShiftModifier)) {
                        event.accepted = true
                        card.document.evaluateCell(card.cellRow)
                    }
                }

                SyntaxHighlighting.SyntaxHighlighter {
                    textEdit: mathEditor
                    definition: "Maxima"
                }
            }
        }

        // Maxima error banner
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: card.errorMessage.length > 0
            type: Kirigami.MessageType.Error
            text: card.errorMessage
        }

        // Evaluated output region
        ColumnLayout {
            Layout.fillWidth: true
            visible: card.outputLatex.length > 0 || card.outputLinear.length > 0 || card.output2D.length > 0
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Separator { Layout.fillWidth: true }

            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Controls.Label {
                    text: card.executionCount > 0 ? ("[%o" + card.executionCount + "]") : "[out]"
                    font.family: Kirigami.Theme.fixedWidthFont.family
                    font.bold: true
                    color: Kirigami.Theme.positiveTextColor
                }

                Controls.ButtonGroup { id: viewModeGroup }

                Controls.ToolButton {
                    Controls.ButtonGroup.group: viewModeGroup
                    checkable: true
                    checked: card.outputViewMode === "math2d"
                    text: i18n("2D Math")
                    font: Kirigami.Theme.smallFont
                    onClicked: card.document.cells.updateOutputViewMode(card.cellRow, "math2d")
                }
                Controls.ToolButton {
                    Controls.ButtonGroup.group: viewModeGroup
                    checkable: true
                    checked: card.outputViewMode === "unicode2d"
                    text: i18n("2D Text")
                    font: Kirigami.Theme.smallFont
                    onClicked: card.document.cells.updateOutputViewMode(card.cellRow, "unicode2d")
                }
                Controls.ToolButton {
                    Controls.ButtonGroup.group: viewModeGroup
                    checkable: true
                    checked: card.outputViewMode === "linear"
                    text: i18n("Linear")
                    font: Kirigami.Theme.smallFont
                    onClicked: card.document.cells.updateOutputViewMode(card.cellRow, "linear")
                }
                Controls.ToolButton {
                    Controls.ButtonGroup.group: viewModeGroup
                    checkable: true
                    checked: card.outputViewMode === "latex"
                    text: i18n("LaTeX")
                    font: Kirigami.Theme.smallFont
                    onClicked: card.document.cells.updateOutputViewMode(card.cellRow, "latex")
                }

                Item { Layout.fillWidth: true }

                Controls.ToolButton {
                    icon.name: "edit-copy"
                    text: i18n("LaTeX")
                    display: Controls.AbstractButton.TextBesideIcon
                    font: Kirigami.Theme.smallFont
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Copy result as LaTeX")
                    onClicked: Workspace.copyToClipboard(card.outputLatex)
                }

                Controls.ToolButton {
                    icon.name: "edit-copy"
                    text: i18n("Maxima")
                    display: Controls.AbstractButton.TextBesideIcon
                    font: Kirigami.Theme.smallFont
                    Controls.ToolTip.visible: hovered
                    Controls.ToolTip.text: i18n("Copy result as Maxima expression")
                    onClicked: Workspace.copyToClipboard(card.outputLinear)
                }
            }

            // 2D Native Qt Math Renderer (Breeze themed)
            Flickable {
                Layout.fillWidth: true
                visible: card.outputViewMode === "math2d" && card.outputLatex.length > 0
                implicitHeight: Math.min(Kirigami.Units.gridUnit * 18, formulaItem.implicitHeight + Kirigami.Units.smallSpacing)
                contentWidth: formulaItem.implicitWidth
                contentHeight: formulaItem.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                MathFormulaItem {
                    id: formulaItem
                    latex: card.outputLatex
                    textColor: Kirigami.Theme.textColor
                    accentColor: Kirigami.Theme.highlightColor
                    fontSize: Math.max(15, AppSettings.editorFontSize * 1.65)
                    width: implicitWidth
                    height: implicitHeight
                }

                Controls.ScrollBar.horizontal: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
            }

            // Automatic fallback note + Maxima 2D Unicode pretty-print when needed or selected
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: card.outputViewMode === "math2d" && formulaItem.fallbackRecommended && card.output2D.length > 0
                type: Kirigami.MessageType.Information
                text: i18n("Showing Maxima 2D pretty-print fallback alongside rendered math for extended TeX macros.")
            }

            Flickable {
                Layout.fillWidth: true
                visible: card.outputViewMode === "unicode2d"
                         || (card.outputViewMode === "math2d" && (formulaItem.fallbackRecommended || card.outputLatex.length === 0))
                implicitHeight: Math.min(Kirigami.Units.gridUnit * 16, unicodeLabel.implicitHeight + Kirigami.Units.smallSpacing * 2)
                contentWidth: unicodeLabel.implicitWidth + Kirigami.Units.smallSpacing * 2
                contentHeight: unicodeLabel.implicitHeight + Kirigami.Units.smallSpacing * 2
                clip: true

                Controls.TextArea {
                    id: unicodeLabel
                    readOnly: true
                    selectByMouse: true
                    text: card.output2D.length > 0 ? card.output2D : card.outputLinear
                    font.family: Kirigami.Theme.fixedWidthFont.family
                    font.pointSize: AppSettings.editorFontSize
                    color: Kirigami.Theme.textColor
                    background: null
                    padding: Kirigami.Units.smallSpacing
                }

                Controls.ScrollBar.horizontal: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
            }

            // Linear or raw LaTeX text view
            Controls.TextArea {
                Layout.fillWidth: true
                visible: card.outputViewMode === "linear" || card.outputViewMode === "latex"
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.Wrap
                text: card.outputViewMode === "linear" ? card.outputLinear : card.outputLatex
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: AppSettings.editorFontSize
                color: Kirigami.Theme.textColor
                background: Rectangle {
                    color: Kirigami.Theme.alternateBackgroundColor
                    radius: Kirigami.Units.cornerRadius
                }
            }
        }

        // Captured inline Maxima plot2d / plot3d output via Gnuplot
        ColumnLayout {
            Layout.fillWidth: true
            visible: card.capturedPlotScript.length > 0
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Separator { Layout.fillWidth: true }

            RowLayout {
                Layout.fillWidth: true
                Kirigami.Icon {
                    source: "office-chart-line"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                }
                Controls.Label {
                    text: i18n("Captured Maxima Plot (Gnuplot)")
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }
                Item { Layout.fillWidth: true }
                Controls.ToolButton {
                    icon.name: "view-right-new"
                    text: i18n("Open in Workbench")
                    display: Controls.AbstractButton.TextBesideIcon
                    font: Kirigami.Theme.smallFont
                    onClicked: Workspace.openPlotInInspector(card.cellId)
                }
                Controls.ToolButton {
                    icon.name: "document-export"
                    text: i18n("SVG")
                    display: Controls.AbstractButton.TextBesideIcon
                    font: Kirigami.Theme.smallFont
                    enabled: AppSettings.gnuplotAvailable
                    onClicked: card.requestExportPlot(card.cellRow, "svg")
                }
            }

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: card.capturedPlotError.length > 0
                type: Kirigami.MessageType.Warning
                text: card.capturedPlotError
            }

            Rectangle {
                Layout.fillWidth: true
                visible: card.capturedPlotSvgPath.length > 0
                implicitHeight: Kirigami.Units.gridUnit * 19
                radius: Kirigami.Units.cornerRadius
                color: Kirigami.Theme.backgroundColor
                border.width: 1
                border.color: Kirigami.Theme.disabledTextColor

                Image {
                    anchors.fill: parent
                    anchors.margins: Kirigami.Units.smallSpacing
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    smooth: true
                    sourceSize.width: Math.max(600, Math.round(width * Screen.devicePixelRatio))
                    source: card.capturedPlotSvgPath.length > 0
                            ? ((card.capturedPlotSvgPath.startsWith("/") ? "file://" : "file:///") + card.capturedPlotSvgPath + "?v=" + card.capturedPlotRevision)
                            : ""
                }
            }
        }
    }
}
