import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

CellCardFrame {
    id: card

    required property string cellInput
    required property bool cellEditing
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
            latexEditorBox.editor.forceActiveFocus()
        }
    }

    function renderCell() {
        card.activated()
        if (card.document) {
            card.document.renderLatexCell(card.cellRow, false)
        }
    }

    railColor: {
        if (card.latexError.length > 0) return Kirigami.Theme.negativeTextColor
        if (card.latexBusy) return Kirigami.Theme.neutralTextColor
        if (card.isActive || latexEditorBox.editorActiveFocus) return Kirigami.Theme.highlightColor
        return "transparent"
    }
    onTitleActivated: card.activated()

    headerLeading: [
        Kirigami.Icon {
            source: "dblatex-symbolic"
            isMask: true
            color: Kirigami.Theme.textColor
            implicitWidth: Kirigami.Units.iconSizes.small
            implicitHeight: Kirigami.Units.iconSizes.small
        },
        Controls.Label {
            text: i18n("LaTeX")
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.disabledTextColor
        },
        Controls.BusyIndicator {
            visible: card.latexBusy
            running: card.latexBusy
            implicitWidth: Kirigami.Units.iconSizes.small
            implicitHeight: Kirigami.Units.iconSizes.small
        }
    ]

    headerTrailing: [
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
        },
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
    ]

    Connections {
        target: card
        function onCellInputChanged() {
            latexEditorBox.syncFromModel(card.cellInput)
        }
    }

    // LaTeX editor (always visible when expanded, like Math cells)
    CodeEditorBox {
        id: latexEditorBox
        visible: !card.cellCollapsed
        document: card.document
        cellRow: card.cellRow
        sourceText: card.cellInput
        syntaxDefinition: "LaTeX"
        accessibleName: i18n("LaTeX cell input")
        minHeight: Kirigami.Units.gridUnit * 3.5
        onActivated: card.activated()
        onShiftEnterPressed: card.renderCell()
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
                x: parent.contentWidth <= parent.width ? Math.max(Kirigami.Units.largeSpacing, (parent.width - implicitWidth) / 2) : Kirigami.Units.largeSpacing
                cache: true
                asynchronous: true
                smooth: true
                mipmap: true
                fillMode: Image.Pad
                source: visible && card.latexSvgPath.length > 0
                        ? ((card.latexSvgPath.startsWith("/") ? "file://" : "file:///") + card.latexSvgPath + "?v=" + card.latexRevision)
                        : ""
            }

            Controls.Label {
                anchors.centerIn: parent
                visible: latexImg.status === Image.Error
                color: Kirigami.Theme.negativeTextColor
                text: i18n("Failed to load rendered LaTeX image.")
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
                   : (parent.contentWidth <= parent.width ? Math.max(Kirigami.Units.largeSpacing, (parent.width - implicitWidth) / 2) : Kirigami.Units.largeSpacing)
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
