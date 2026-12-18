import QtQuick
import QtQuick.Dialogs
import dk.insanitysmp.smaxplus 1.0

Item {
    id: dialogs

    property NotebookDocument document: null
    property int targetRow: -1
    property bool linkMode: false
    property string defaultSuffix: "png"
    property bool enabledCondition: true

    function openImage() {
        openLoader.active = true
        if (openLoader.item) openLoader.item.open()
    }

    function openLinkSave() {
        linkSaveLoader.active = true
        if (linkSaveLoader.item) linkSaveLoader.item.open()
    }

    function openExport() {
        exportLoader.active = true
        if (exportLoader.item) exportLoader.item.open()
    }

    Loader {
        id: openLoader
        active: false
        sourceComponent: FileDialog {
            title: dialogs.linkMode ? i18n("Link Image File") : i18n("Choose Image")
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
                if (dialogs.document && dialogs.targetRow >= 0 && dialogs.enabledCondition) {
                    dialogs.document.setImageFromUrl(dialogs.targetRow, selectedFile, !dialogs.linkMode)
                }
            }
        }
    }

    Loader {
        id: linkSaveLoader
        active: false
        sourceComponent: FileDialog {
            title: i18n("Save and Link Image")
            fileMode: FileDialog.SaveFile
            defaultSuffix: dialogs.defaultSuffix
            nameFilters: [
                i18n("Image (*.%1)", defaultSuffix),
                i18n("All files (*)")
            ]
            onAccepted: {
                if (dialogs.document && dialogs.targetRow >= 0 && dialogs.enabledCondition) {
                    dialogs.document.convertImageToLinkedUrl(dialogs.targetRow, selectedFile)
                }
            }
        }
    }

    Loader {
        id: exportLoader
        active: false
        sourceComponent: FileDialog {
            title: i18n("Save Image As")
            fileMode: FileDialog.SaveFile
            defaultSuffix: dialogs.defaultSuffix
            nameFilters: [
                i18n("Image (*.%1)", defaultSuffix),
                i18n("All files (*)")
            ]
            onAccepted: {
                if (dialogs.targetRow >= 0 && dialogs.enabledCondition) {
                    Workspace.exportCellImageUrl(dialogs.targetRow, selectedFile)
                }
            }
        }
    }
}
