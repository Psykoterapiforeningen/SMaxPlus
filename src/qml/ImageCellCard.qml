import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Kirigami.AbstractCard {
    id: card

    required property NotebookDocument document
    required property int cellRow
    required property bool imageEmbedded
    required property string imageMimeType
    required property string imageFilePath
    required property string imageCaption
    required property int imageWidthPercent
    required property string imageAlignment
    required property string imagePreviewPath
    required property string imageError
    required property int imageRevision
    required property int imageNaturalWidth
    required property int imageNaturalHeight
    required property real imageByteSize
    required property bool imageHasContent
    required property bool cellCollapsed
    required property string cellSummary
    required property real stableCardWidth
    property bool isActive: false

    property bool showSettings: false
    property bool pendingLinkMode: false

    signal activated()

    readonly property real kLargeEmbeddedBytes: 10 * 1024 * 1024
    readonly property bool isLargeEmbedded: card.imageEmbedded && card.imageByteSize > kLargeEmbeddedBytes

    function focusPrimaryEditor() {
        if (!card.cellCollapsed) {
            bodyFocusScope.forceActiveFocus()
        }
    }

    function formatByteSize(bytes) {
        if (bytes < 1024) return i18n("%1 B", Math.round(bytes))
        if (bytes < 1024 * 1024) return i18n("%1 KB", (bytes / 1024).toFixed(1))
        return i18n("%1 MB", (bytes / (1024 * 1024)).toFixed(1))
    }

    function openImagePicker(linkOnly) {
        card.activated()
        card.pendingLinkMode = Boolean(linkOnly)
        openImageDialog.open()
    }

    showClickFeedback: false

    FileDialog {
        id: openImageDialog
        title: card.pendingLinkMode ? i18n("Link Image File") : i18n("Choose Image")
        fileMode: FileDialog.OpenFile
        nameFilters: [
            i18n("Images (*.png *.jpg *.jpeg *.svg *.webp *.gif *.bmp)"),
            i18n("PNG (*.png)"),
            i18n("JPEG (*.jpg *.jpeg)"),
            i18n("SVG (*.svg)"),
            i18n("WebP (*.webp)"),
            i18n("GIF (*.gif)"),
            i18n("BMP (*.bmp)"),
            i18n("All files (*)")
        ]
        onAccepted: {
            if (card.document) {
                card.document.setImageFromUrl(card.cellRow, selectedFile, !card.pendingLinkMode)
            }
        }
    }

    FileDialog {
        id: linkSaveDialog
        title: i18n("Save and Link Image")
        fileMode: FileDialog.SaveFile
        defaultSuffix: card.imageMimeType === "image/jpeg" ? "jpg"
                       : (card.imageMimeType === "image/svg+xml" ? "svg"
                       : (card.imageMimeType === "image/webp" ? "webp"
                       : (card.imageMimeType === "image/gif" ? "gif"
                       : (card.imageMimeType === "image/bmp" ? "bmp" : "png"))))
        nameFilters: [
            i18n("Image (*.%1)", defaultSuffix),
            i18n("All files (*)")
        ]
        onAccepted: {
            if (card.document) {
                card.document.convertImageToLinkedUrl(card.cellRow, selectedFile)
            }
        }
    }

    FileDialog {
        id: exportImageDialog
        title: i18n("Save Image As")
        fileMode: FileDialog.SaveFile
        defaultSuffix: card.imageMimeType === "image/jpeg" ? "jpg"
                       : (card.imageMimeType === "image/svg+xml" ? "svg"
                       : (card.imageMimeType === "image/webp" ? "webp"
                       : (card.imageMimeType === "image/gif" ? "gif"
                       : (card.imageMimeType === "image/bmp" ? "bmp" : "png"))))
        nameFilters: [
            i18n("Image (*.%1)", defaultSuffix),
            i18n("All files (*)")
        ]
        onAccepted: {
            Workspace.exportCellImageUrl(card.cellRow, selectedFile)
        }
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        // Cell header bar
        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Controls.ToolButton {
                icon.name: card.cellCollapsed ? "go-next" : "go-down"
                display: Controls.AbstractButton.IconOnly
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: card.cellCollapsed ? i18n("Expand cell") : i18n("Collapse cell")
                onClicked: card.document.cells.setCollapsed(card.cellRow, !card.cellCollapsed)
            }

            Kirigami.Icon {
                source: "insert-image"
                implicitWidth: Kirigami.Units.iconSizes.small
                implicitHeight: Kirigami.Units.iconSizes.small
            }

            Controls.Label {
                text: i18n("Image")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }

            Controls.Label {
                visible: card.imageHasContent && !card.imageEmbedded
                text: i18n("(Linked)")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }

            Controls.Label {
                visible: card.cellCollapsed
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: Kirigami.Theme.disabledTextColor
                text: card.cellSummary
            }

            Item { Layout.fillWidth: true; visible: !card.cellCollapsed }

            Controls.ToolButton {
                visible: !card.cellCollapsed && card.imageHasContent
                icon.name: "configure"
                checkable: true
                checked: card.showSettings
                display: Controls.AbstractButton.IconOnly
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Image display & storage settings")
                onClicked: {
                    card.activated()
                    card.showSettings = !card.showSettings
                }
            }

            Controls.ToolButton {
                visible: !card.cellCollapsed && card.imageHasContent
                icon.name: "document-open"
                display: Controls.AbstractButton.IconOnly
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Replace image…")
                onClicked: card.openImagePicker(!card.imageEmbedded)
            }

            Controls.ToolButton {
                visible: !card.cellCollapsed && card.imagePreviewPath.length > 0
                icon.name: "edit-copy"
                display: Controls.AbstractButton.IconOnly
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Copy image to clipboard")
                onClicked: {
                    card.activated()
                    Workspace.copyCellImage(card.cellRow)
                }
            }

            Controls.ToolButton {
                visible: !card.cellCollapsed && card.imagePreviewPath.length > 0
                icon.name: "document-save"
                display: Controls.AbstractButton.IconOnly
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Save image to file…")
                onClicked: {
                    card.activated()
                    exportImageDialog.open()
                }
            }

            Controls.ToolButton {
                icon.name: "go-up"
                display: Controls.AbstractButton.IconOnly
                enabled: card.cellRow > 0
                onClicked: card.document.moveCellUp(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "go-down"
                display: Controls.AbstractButton.IconOnly
                enabled: card.document && card.cellRow + 1 < card.document.cells.count
                onClicked: card.document.moveCellDown(card.cellRow)
            }

            Controls.ToolButton {
                icon.name: "edit-delete"
                display: Controls.AbstractButton.IconOnly
                onClicked: card.document.removeCell(card.cellRow)
            }
        }

        // Collapsible display & storage settings bar
        Rectangle {
            Layout.fillWidth: true
            visible: !card.cellCollapsed && card.showSettings && card.imageHasContent
            implicitHeight: settingsCol.implicitHeight + Kirigami.Units.mediumSpacing * 2
            radius: Kirigami.Units.cornerRadius
            color: Kirigami.Theme.alternateBackgroundColor
            border.width: 1
            border.color: Kirigami.Theme.disabledTextColor

            ColumnLayout {
                id: settingsCol
                anchors.fill: parent
                anchors.margins: Kirigami.Units.mediumSpacing
                spacing: Kirigami.Units.smallSpacing

                // Caption
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        text: i18n("Caption:")
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 4.5
                    }

                    Controls.TextField {
                        id: captionField
                        Layout.fillWidth: true
                        placeholderText: i18n("Optional caption shown below the image and in exports")
                        text: card.imageCaption
                        onTextEdited: {
                            if (card.document) {
                                card.document.setImageCaption(card.cellRow, text)
                            }
                        }
                        Connections {
                            target: card
                            function onImageCaptionChanged() {
                                if (captionField.text !== card.imageCaption) {
                                    captionField.text = card.imageCaption
                                }
                            }
                        }
                    }
                }

                // Width & Alignment
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.mediumSpacing

                    Controls.Label {
                        text: i18n("Width:")
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 4.5
                    }

                    Controls.CheckBox {
                        id: autoWidthCheck
                        text: i18n("Auto")
                        checked: card.imageWidthPercent === 0
                        onToggled: {
                            if (card.document) {
                                card.document.setImageWidthPercent(card.cellRow, checked ? 0 : 75)
                            }
                        }
                    }

                    Controls.Slider {
                        Layout.fillWidth: true
                        enabled: card.imageWidthPercent > 0
                        from: 10
                        to: 100
                        stepSize: 5
                        value: card.imageWidthPercent > 0 ? card.imageWidthPercent : 100
                        onMoved: {
                            if (card.document) {
                                card.document.setImageWidthPercent(card.cellRow, Math.round(value))
                            }
                        }
                    }

                    Controls.SpinBox {
                        enabled: card.imageWidthPercent > 0
                        from: 10
                        to: 100
                        stepSize: 5
                        value: card.imageWidthPercent > 0 ? card.imageWidthPercent : 100
                        textFromValue: function(val) { return val + "%" }
                        valueFromText: function(txt) { return parseInt(txt) || 100 }
                        onValueModified: {
                            if (card.document) {
                                card.document.setImageWidthPercent(card.cellRow, value)
                            }
                        }
                    }

                    Controls.Label {
                        text: i18n("Align:")
                    }

                    RowLayout {
                        spacing: 2
                        Controls.ToolButton {
                            icon.name: "format-justify-left"
                            checkable: true
                            checked: card.imageAlignment === "left"
                            display: Controls.AbstractButton.IconOnly
                            Controls.ToolTip.visible: hovered
                            Controls.ToolTip.text: i18n("Align left")
                            onClicked: if (card.document) card.document.setImageAlignment(card.cellRow, "left")
                        }
                        Controls.ToolButton {
                            icon.name: "format-justify-center"
                            checkable: true
                            checked: card.imageAlignment !== "left" && card.imageAlignment !== "right"
                            display: Controls.AbstractButton.IconOnly
                            Controls.ToolTip.visible: hovered
                            Controls.ToolTip.text: i18n("Align center")
                            onClicked: if (card.document) card.document.setImageAlignment(card.cellRow, "center")
                        }
                        Controls.ToolButton {
                            icon.name: "format-justify-right"
                            checkable: true
                            checked: card.imageAlignment === "right"
                            display: Controls.AbstractButton.IconOnly
                            Controls.ToolTip.visible: hovered
                            Controls.ToolTip.text: i18n("Align right")
                            onClicked: if (card.document) card.document.setImageAlignment(card.cellRow, "right")
                        }
                    }
                }

                // Storage mode (Embedded <-> Linked)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        text: i18n("Storage:")
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 4.5
                    }

                    Controls.Label {
                        Layout.fillWidth: true
                        elide: Text.ElideMiddle
                        font: Kirigami.Theme.smallFont
                        color: Kirigami.Theme.disabledTextColor
                        text: card.imageEmbedded
                              ? i18n("Embedded in notebook (%1)", card.formatByteSize(card.imageByteSize))
                              : i18n("Linked file: %1", card.imageFilePath)
                    }

                    Controls.Button {
                        visible: !card.imageEmbedded
                        text: i18n("Reload")
                        icon.name: "view-refresh"
                        onClicked: if (card.document) card.document.refreshImageCell(card.cellRow)
                    }

                    Controls.Button {
                        visible: !card.imageEmbedded
                        text: i18n("Embed in Notebook")
                        icon.name: "document-import"
                        onClicked: if (card.document) card.document.convertImageToEmbedded(card.cellRow)
                    }

                    Controls.Button {
                        visible: card.imageEmbedded
                        text: i18n("Link to File…")
                        icon.name: "insert-link"
                        onClicked: linkSaveDialog.open()
                    }
                }
            }
        }

        // Missing/invalid linked file error banner
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: !card.cellCollapsed && card.imageError.length > 0
            type: Kirigami.MessageType.Error
            text: card.imageError
            actions: [
                Kirigami.Action {
                    text: i18n("Locate File…")
                    icon.name: "document-open"
                    onTriggered: card.openImagePicker(true)
                },
                Kirigami.Action {
                    text: i18n("Retry")
                    icon.name: "view-refresh"
                    onTriggered: if (card.document) card.document.refreshImageCell(card.cellRow)
                }
            ]
        }

        // Large embedded image warning banner (> 10 MB)
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: !card.cellCollapsed && card.isLargeEmbedded
            type: Kirigami.MessageType.Warning
            text: i18n("This embedded image is %1, which may make the notebook file large. Consider linking to an external file instead.",
                       card.formatByteSize(card.imageByteSize))
            actions: [
                Kirigami.Action {
                    text: i18n("Link to File…")
                    icon.name: "insert-link"
                    onTriggered: linkSaveDialog.open()
                }
            ]
        }

        // Interactive drop/paste body
        FocusScope {
            id: bodyFocusScope
            Layout.fillWidth: true
            visible: !card.cellCollapsed
            implicitHeight: bodyContent.implicitHeight

            Keys.onPressed: (event) => {
                if (event.matches(StandardKey.Paste)) {
                    event.accepted = true
                    if (card.document) {
                        card.document.pasteImageFromClipboard(card.cellRow)
                    }
                    return
                }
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
            }

            ColumnLayout {
                id: bodyContent
                width: parent.width
                spacing: Kirigami.Units.smallSpacing

                // Empty placeholder drop zone
                Rectangle {
                    Layout.fillWidth: true
                    visible: !card.imageHasContent
                    implicitHeight: placeholderCol.implicitHeight + Kirigami.Units.largeSpacing * 2
                    radius: Kirigami.Units.cornerRadius
                    color: dropArea.containsDrag
                           ? Qt.rgba(Kirigami.Theme.highlightColor.r,
                                     Kirigami.Theme.highlightColor.g,
                                     Kirigami.Theme.highlightColor.b, 0.12)
                           : Kirigami.Theme.alternateBackgroundColor
                    border.width: dropArea.containsDrag || bodyFocusScope.activeFocus ? 2 : 1
                    border.color: dropArea.containsDrag || bodyFocusScope.activeFocus
                                  ? Kirigami.Theme.highlightColor
                                  : Kirigami.Theme.disabledTextColor

                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            card.activated()
                            bodyFocusScope.forceActiveFocus()
                        }
                    }

                    ColumnLayout {
                        id: placeholderCol
                        anchors.centerIn: parent
                        width: parent.width - Kirigami.Units.largeSpacing * 2
                        spacing: Kirigami.Units.smallSpacing

                        Kirigami.Icon {
                            Layout.alignment: Qt.AlignHCenter
                            source: "insert-image"
                            implicitWidth: Kirigami.Units.iconSizes.large
                            implicitHeight: Kirigami.Units.iconSizes.large
                            color: Kirigami.Theme.disabledTextColor
                        }

                        Controls.Label {
                            Layout.alignment: Qt.AlignHCenter
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                            text: i18n("Drop an image here, choose a file, or paste from clipboard (Ctrl+V)")
                            color: Kirigami.Theme.disabledTextColor
                        }

                        RowLayout {
                            Layout.alignment: Qt.AlignHCenter
                            spacing: Kirigami.Units.smallSpacing

                            Controls.Button {
                                text: i18n("Choose Image…")
                                icon.name: "document-open"
                                onClicked: card.openImagePicker(false)
                            }

                            Controls.Button {
                                text: i18n("Link File…")
                                icon.name: "insert-link"
                                onClicked: card.openImagePicker(true)
                            }

                            Controls.Button {
                                text: i18n("Paste from Clipboard")
                                icon.name: "edit-paste"
                                onClicked: {
                                    card.activated()
                                    if (card.document) {
                                        card.document.pasteImageFromClipboard(card.cellRow)
                                    }
                                }
                            }
                        }
                    }
                }

                // Rendered image display
                Item {
                    id: imageContainer
                    Layout.fillWidth: true
                    visible: card.imagePreviewPath.length > 0

                    readonly property real maxAvailableWidth: Math.max(120, card.stableCardWidth - Kirigami.Units.largeSpacing * 2)
                    readonly property real targetWidth: {
                        if (card.imageWidthPercent >= 10 && card.imageWidthPercent <= 100) {
                            return maxAvailableWidth * (card.imageWidthPercent / 100.0)
                        }
                        if (card.imageNaturalWidth > 0) {
                            return Math.min(maxAvailableWidth, card.imageNaturalWidth)
                        }
                        return maxAvailableWidth
                    }
                    readonly property real targetHeight: {
                        if (card.imageNaturalWidth > 0 && card.imageNaturalHeight > 0) {
                            return Math.max(24, targetWidth * (card.imageNaturalHeight / card.imageNaturalWidth))
                        }
                        return renderedImage.implicitHeight > 0 ? renderedImage.implicitHeight : Kirigami.Units.gridUnit * 10
                    }

                    implicitHeight: targetHeight + Kirigami.Units.smallSpacing

                    Rectangle {
                        id: imageFrame
                        width: imageContainer.targetWidth
                        height: imageContainer.targetHeight
                        x: card.imageAlignment === "left"
                           ? 0
                           : (card.imageAlignment === "right"
                              ? Math.max(0, imageContainer.width - width)
                              : Math.max(0, (imageContainer.width - width) / 2))
                        y: Kirigami.Units.smallSpacing / 2
                        color: "transparent"
                        border.width: dropArea.containsDrag ? 2 : 0
                        border.color: Kirigami.Theme.highlightColor

                        Image {
                            id: renderedImage
                            anchors.fill: parent
                            cache: false
                            asynchronous: false
                            smooth: true
                            mipmap: true
                            fillMode: Image.PreserveAspectFit
                            sourceSize: card.imageMimeType === "image/svg+xml"
                                        ? Qt.size(Math.ceil(imageContainer.targetWidth * 2),
                                                  Math.ceil(imageContainer.targetHeight * 2))
                                        : Qt.size(0, 0)
                            source: card.imagePreviewPath.length > 0
                                    ? ((card.imagePreviewPath.startsWith("/") ? "file://" : "file:///")
                                       + card.imagePreviewPath + "?v=" + card.imageRevision)
                                    : ""
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                card.activated()
                                bodyFocusScope.forceActiveFocus()
                            }
                        }
                    }
                }

                // Optional caption below image
                Controls.Label {
                    Layout.fillWidth: true
                    visible: card.imagePreviewPath.length > 0 && card.imageCaption.trim().length > 0
                    text: card.imageCaption
                    wrapMode: Text.WordWrap
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                    horizontalAlignment: card.imageAlignment === "left"
                                         ? Text.AlignLeft
                                         : (card.imageAlignment === "right" ? Text.AlignRight : Text.AlignHCenter)
                }
            }

            DropArea {
                id: dropArea
                anchors.fill: parent
                keys: ["text/uri-list"]
                onEntered: (drag) => {
                    if (drag.hasUrls && drag.urls.length > 0) {
                        drag.accept(Qt.CopyAction)
                    } else {
                        drag.accepted = false
                    }
                }
                onDropped: (drop) => {
                    if (drop.hasUrls && drop.urls.length > 0 && card.document) {
                        card.activated()
                        card.document.setImageFromUrl(card.cellRow, drop.urls[0], card.imageHasContent ? card.imageEmbedded : true)
                    }
                }
            }
        }
    }
}
