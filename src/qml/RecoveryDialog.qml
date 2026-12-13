import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Dialog {
    id: dialog

    title: i18n("Recover Notebooks")
    objectName: "recoveryDialog"
    standardButtons: Kirigami.Dialog.Close
    preferredWidth: Kirigami.Units.gridUnit * 32
    padding: Kirigami.Units.largeSpacing
    modal: true

    property int pendingDiscard: -1
    property string errorMessage: ""
    // Handling an entry can immediately destroy its delegate.
    function handleEntry(index, discard) {
        pendingDiscard = -1
        errorMessage = ""
        const before = Workspace.recoveryEntries.length
        if (discard)
            Workspace.discardRecovery(index)
        else
            Workspace.recoverNotebook(index)
        if (Workspace.recoveryEntries.length === before)
            errorMessage = Workspace.notificationText
        if (Workspace.recoveryEntries.length === 0)
            close()
    }

    onClosed: {
        pendingDiscard = -1
        errorMessage = ""
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: i18n("SMaxPlus found unsaved work. Recover a copy in a new tab or close this window to decide later. Your original files will stay unchanged.")
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: dialog.errorMessage.length > 0
            type: Kirigami.MessageType.Error
            text: dialog.errorMessage
        }
        Repeater {
            model: Workspace.recoveryEntries
            delegate: ColumnLayout {
                id: row
                required property int index
                required property var modelData
                readonly property bool confirming: dialog.pendingDiscard === index
                Layout.fillWidth: true

                Kirigami.Separator { Layout.fillWidth: true }
                Controls.Label {
                    Layout.fillWidth: true
                    font.bold: true
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    text: row.modelData.title || i18n("Untitled Notebook")
                }
                Controls.Label {
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAnywhere
                    visible: text.length > 0
                    text: row.modelData.source || ""
                }
                Controls.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: row.modelData.modified.toLocaleString(Qt.locale(), Locale.ShortFormat)
                          + (row.modelData.count === undefined ? ""
                             : i18np(" · %1 cell", " · %1 cells", row.modelData.count))
                }
                Controls.Label {
                    Layout.fillWidth: true
                    visible: row.confirming
                    wrapMode: Text.WordWrap
                    text: i18n("Permanently delete this recovery copy?")
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    Controls.Button {
                        text: row.confirming ? i18n("Cancel") : i18n("Discard…")
                        onClicked: dialog.pendingDiscard = row.confirming ? -1 : row.index
                    }
                    Controls.Button {
                        text: row.confirming ? i18n("Delete Copy") : i18n("Recover")
                        icon.name: row.confirming ? "edit-delete" : "document-open"
                        onClicked: dialog.handleEntry(row.index, row.confirming)
                    }
                }
            }
        }
    }
}
