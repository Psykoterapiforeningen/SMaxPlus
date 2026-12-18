import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.syntaxhighlighting as SyntaxHighlighting
import dk.insanitysmp.smaxplus 1.0
import "EditorFocus.js" as EditorFocus

Kirigami.AbstractCard {
    id: card

    required property NotebookDocument document
    required property string cellId
    required property int cellRow
    required property string cellInput
    required property bool cellEditing
    required property bool cellCollapsed
    required property string cellSummary
    required property string cellTitle
    required property string latexSvgPath
    required property string latexError
    required property bool latexBusy
    required property int latexRevision
    required property bool latexFallback
    property bool isActive: false

    signal activated()
    signal requestOpenNotebookConfig()

    function focusPrimaryEditor() {
        if (!card.cellCollapsed) {
            latexEditor.forceActiveFocus()
        }
    }

    function renderCell() {
        card.activated()
        if (card.document) {
            card.document.renderLatexCell(card.cellRow, false)
        }
    }

    showClickFeedback: false

    // Subtle Breeze left accent rail
    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: 3
        radius: 1.5
        color: {
            if (card.latexError.length > 0) return Kirigami.Theme.negativeTextColor
            if (card.latexBusy) return Kirigami.Theme.neutralTextColor
            if (card.isActive || latexEditor.activeFocus) return Kirigami.Theme.highlightColor
            return "transparent"
        }
    }

    Connections {
        target: card
        function onCellInputChanged() {
            if (latexEditor.text !== card.cellInput) {
                const pos = Math.min(latexEditor.cursorPosition, card.cellInput.length)
                latexEditor.text = card.cellInput
                latexEditor.cursorPosition = pos
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Controls.ToolButton {
                icon.name: card.cellCollapsed ? "go-next" : "go-down"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: card.cellCollapsed ? i18n("Expand cell") : i18n("Collapse cell")
                onClicked: card.document.cells.setCollapsed(card.cellRow, !card.cellCollapsed)
            }

            Kirigami.Icon {
                source: "dblatex-symbolic"
                isMask: true
                color: Kirigami.Theme.textColor
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
            }

            Controls.Label {
                text: i18n("LaTeX")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }

            Controls.BusyIndicator {
                visible: card.latexBusy
                running: card.latexBusy
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
            }

            CellTitleEditor {
                document: card.document
                cellRow: card.cellRow
                cellTitle: card.cellTitle
                cellSummary: card.cellSummary
                cellCollapsed: card.cellCollapsed
                onActivated: card.activated()
            }

            Controls.ToolButton {
                visible: !card.cellCollapsed
                icon.name: "document-properties"
                text: i18n("Preamble")
                display: Controls.AbstractButton.TextBesideIcon
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Configure notebook LaTeX preamble")
                onClicked: {
                    card.activated()
                    card.requestOpenNotebookConfig()
                }
            }

            Controls.ToolButton {
                visible: !card.cellCollapsed
                icon.name: "media-playback-start"
                text: i18n("Render")
                display: Controls.AbstractButton.TextBesideIcon
                enabled: !card.latexBusy
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Render LaTeX cell (Shift+Enter)")
                onClicked: card.renderCell()
            }

            CellPageMoveButton {
                document: card.document
                cellId: card.cellId
            }

            CellDragHandle {
                document: card.document
                cellRow: card.cellRow
            }

            Controls.ToolButton {
                icon.name: "go-up"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Move cell up")
                enabled: card.cellRow > 0
                onClicked: card.document.moveCellUp(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "go-down"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Move cell down")
                enabled: card.document && card.cellRow + 1 < card.document.cells.count
                onClicked: card.document.moveCellDown(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "edit-delete"
                display: Controls.AbstractButton.IconOnly
                Accessible.name: Controls.ToolTip.text
                Controls.ToolTip.visible: hovered || activeFocus
                Controls.ToolTip.text: i18n("Delete cell")
                onClicked: card.document.removeCell(card.cellRow)
            }
        }

        // LaTeX editor (always visible when expanded, like Math cells)
        Rectangle {
            Layout.fillWidth: true
            visible: !card.cellCollapsed
            implicitHeight: Math.max(Kirigami.Units.gridUnit * 3.5, latexEditor.implicitHeight + Kirigami.Units.smallSpacing)
            radius: Kirigami.Units.cornerRadius
            color: Kirigami.Theme.alternateBackgroundColor
            border.width: latexEditor.activeFocus ? 2 : 1
            border.color: latexEditor.activeFocus ? Kirigami.Theme.highlightColor : Kirigami.Theme.disabledTextColor

            Controls.TextArea {
                id: latexEditor
                Accessible.name: i18n("LaTeX cell input")
                anchors.fill: parent
                text: card.cellInput
                wrapMode: TextEdit.Wrap
                selectByMouse: true
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: AppSettings.editorFontSize
                background: null
                padding: Kirigami.Units.smallSpacing

                onActiveFocusChanged: if (activeFocus) card.activated()

                onTextChanged: {
                    if (text !== card.cellInput && card.document) {
                        card.document.cells.updateInput(card.cellRow, text)
                    }
                }

                Keys.onPressed: (event) => {
                    if (EditorFocus.move(latexEditor, event, false)) return
                    if (event.matches(StandardKey.Undo)) {
                        event.accepted = true
                        if (card.document && card.document.canUndo) {
                            card.document.undo()
                        }
                        return
                    }
                    if (event.matches(StandardKey.Redo)) {
                        event.accepted = true
                        if (card.document && card.document.canRedo) {
                            card.document.redo()
                        }
                        return
                    }
                    if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                        && (event.modifiers & Qt.ShiftModifier)) {
                        event.accepted = true
                        card.renderCell()
                    }
                }

                SyntaxHighlighting.SyntaxHighlighter {
                    textEdit: latexEditor
                    definition: "LaTeX"
                }
            }
        }

        // LaTeX error banner
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: !card.cellCollapsed && card.latexError.length > 0
            type: Kirigami.MessageType.Error
            text: card.latexError
        }

        // Rendered LaTeX result below the editor (like Math cell output)
        ColumnLayout {
            Layout.fillWidth: true
            visible: !card.cellCollapsed && card.cellInput.trim().length > 0
                     && ((!card.latexFallback && card.latexSvgPath.length > 0) || card.latexFallback)
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Separator {
                Layout.fillWidth: true
            }

            // pdflatex SVG output
            Flickable {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                Layout.bottomMargin: Kirigami.Units.smallSpacing
                Layout.leftMargin: Kirigami.Units.mediumSpacing
                Layout.rightMargin: Kirigami.Units.mediumSpacing
                visible: !card.latexFallback && card.latexSvgPath.length > 0
                implicitHeight: Math.max(Kirigami.Units.gridUnit * 2.5, latexImg.implicitHeight + Kirigami.Units.largeSpacing * 2)
                contentWidth: Math.max(width, latexImg.implicitWidth + Kirigami.Units.largeSpacing * 2)
                contentHeight: Math.max(height, latexImg.implicitHeight + Kirigami.Units.largeSpacing * 2)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.HorizontalFlick

                Controls.ScrollBar.horizontal: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }

                Image {
                    id: latexImg
                    anchors.verticalCenter: parent.verticalCenter
                    x: contentWidth <= parent.width ? Math.max(Kirigami.Units.largeSpacing, (parent.width - implicitWidth) / 2) : Kirigami.Units.largeSpacing
                    cache: true
                    asynchronous: true
                    smooth: true
                    mipmap: true
                    fillMode: Image.Pad
                    source: visible && card.latexSvgPath.length > 0
                            ? ((card.latexSvgPath.startsWith("/") ? "file://" : "file:///") + card.latexSvgPath + "?v=" + card.latexRevision)
                            : ""
                }
            }

            // Native built-in math renderer fallback
            Flickable {
                id: latexFallbackFlick
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                Layout.bottomMargin: Kirigami.Units.smallSpacing
                Layout.leftMargin: Kirigami.Units.mediumSpacing
                Layout.rightMargin: Kirigami.Units.mediumSpacing
                visible: card.latexFallback
                implicitHeight: Math.max(Kirigami.Units.gridUnit * 2.5, fallbackFormula.implicitHeight + Kirigami.Units.largeSpacing * 2)
                contentWidth: Math.max(width, fallbackFormula.implicitWidth + Kirigami.Units.largeSpacing * 2)
                contentHeight: Math.max(height, fallbackFormula.implicitHeight + Kirigami.Units.largeSpacing * 2)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.HorizontalFlick

                Controls.ScrollBar.horizontal: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }

                MathFormulaItem {
                    id: fallbackFormula
                    readonly property bool overflowX: latexFallbackFlick.width > 0
                                                      && implicitWidth + Kirigami.Units.largeSpacing * 2 > latexFallbackFlick.width
                    anchors.verticalCenter: parent.verticalCenter
                    x: overflowX
                       ? latexFallbackFlick.contentX
                       : (contentWidth <= parent.width ? Math.max(Kirigami.Units.largeSpacing, (parent.width - implicitWidth) / 2) : Kirigami.Units.largeSpacing)
                    width: overflowX ? latexFallbackFlick.width : implicitWidth
                    height: implicitHeight
                    viewportX: overflowX ? Math.max(0, latexFallbackFlick.contentX - Kirigami.Units.largeSpacing) : 0
                    latex: visible ? (card.document ? card.document.latexFallbackText(card.cellInput) : card.cellInput) : ""
                    textColor: Kirigami.Theme.textColor
                    fontSize: AppSettings.editorFontSize + 5
                }
            }

            Controls.Label {
                Layout.alignment: Qt.AlignRight
                visible: card.latexFallback
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
                text: card.document && !card.document.externalLatexAllowed
                      ? i18n("Built-in math renderer. To use external LaTeX, choose Notebook → Trust Notebook LaTeX.")
                      : !AppSettings.usePdflatex
                          ? i18n("Built-in math renderer (pdflatex disabled in Settings)")
                          : i18n("Built-in math renderer (pdflatex or dvisvgm not found)")
            }
        }
    }
}
