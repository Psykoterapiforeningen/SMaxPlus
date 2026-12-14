import QtQuick
import org.kde.kirigami as Kirigami

Kirigami.InlineMessage {
    id: root
    objectName: "toolInstallMessage"

    property bool showSettingsAction: true
    signal openSettings()

    readonly property bool missingMaxima: !AppSettings.maximaAvailable
    readonly property bool missingGnuplot: !AppSettings.gnuplotAvailable
    readonly property bool invalidMaximaPath: missingMaxima && AppSettings.maximaPath.trim().length > 0
    readonly property bool invalidGnuplotPath: missingGnuplot && AppSettings.gnuplotPath.trim().length > 0
    readonly property bool invalidPath: invalidMaximaPath || invalidGnuplotPath

    // Kirigami's close button assigns visible directly. Reapply visibility
    // when the missing tools change, even after a plot warning was dismissed.
    Binding on visible {
        value: ToolInstaller.busy || ToolInstaller.awaitingConfirmation
               || root.missingMaxima || root.missingGnuplot
    }
    showCloseButton: showSettingsAction && !missingMaxima && !ToolInstaller.busy
                     && !ToolInstaller.awaitingConfirmation
    type: ToolInstaller.busy || ToolInstaller.awaitingConfirmation ? Kirigami.MessageType.Information
          : missingMaxima || ToolInstaller.error.length > 0 ? Kirigami.MessageType.Error
          : Kirigami.MessageType.Warning
    text: {
        if (ToolInstaller.awaitingConfirmation)
            return i18n("%1 Nothing is downloaded until you allow it.",
                        ToolInstaller.activity.length > 0 ? ToolInstaller.activity : "")
        if (ToolInstaller.busy)
            return ToolInstaller.activity.length > 0
                   ? ToolInstaller.activity
                   : i18n("Installing tools… Approve any prompts from your system to continue.")
        if (invalidPath)
            return i18n("A tool could not be found at the path in Settings. Use auto-detection to clear missing paths or correct them in Settings.")
        if (ToolInstaller.error.length > 0)
            return ToolInstaller.error
        if (!ToolInstaller.supported)
            return i18n("Install the missing tools from the links below or with your software manager, then select Re-check Tools in Settings.")
        if (missingMaxima && missingGnuplot)
            return i18n("Install Maxima to evaluate math cells and Gnuplot to render plots.")
        if (missingMaxima)
            return i18n("Install Maxima to evaluate math cells.")
        return i18n("Install Gnuplot to render plots. You can still evaluate math cells and generate plot scripts.")
    }

    actions: [
        Kirigami.Action {
            objectName: "installToolsAction"
            visible: root.invalidPath || ToolInstaller.supported
            enabled: visible && !ToolInstaller.busy
            icon.name: root.invalidPath ? "view-refresh" : "download"
            text: {
                if (root.invalidPath)
                    return i18n("Use Auto-Detection")
                if (root.missingMaxima && root.missingGnuplot)
                    return i18n("Install Maxima and Gnuplot")
                return root.missingMaxima ? i18n("Install Maxima") : i18n("Install Gnuplot")
            }
            onTriggered: {
                if (root.invalidPath) {
                    if (root.invalidMaximaPath)
                        AppSettings.maximaPath = ""
                    if (root.invalidGnuplotPath)
                        AppSettings.gnuplotPath = ""
                } else {
                    ToolInstaller.installMissing()
                }
            }
        },
        Kirigami.Action {
            objectName: "downloadToolsAction"
            visible: ToolInstaller.awaitingConfirmation
            text: i18n("Download and Install")
            icon.name: "download"
            onTriggered: ToolInstaller.confirmDownloads()
        },
        Kirigami.Action {
            objectName: "declineDownloadAction"
            visible: ToolInstaller.awaitingConfirmation
            text: i18n("Not Now")
            icon.name: "dialog-cancel"
            onTriggered: ToolInstaller.cancel()
        },
        Kirigami.Action {
            objectName: "getMaximaAction"
            visible: !ToolInstaller.supported && root.missingMaxima && !root.invalidPath
            text: i18n("Get Maxima…")
            icon.name: "internet-web-browser"
            onTriggered: Qt.openUrlExternally("https://maxima.sourceforge.io/download.html")
        },
        Kirigami.Action {
            objectName: "getGnuplotAction"
            visible: !ToolInstaller.supported && root.missingGnuplot && !root.invalidPath
            text: i18n("Get Gnuplot…")
            icon.name: "internet-web-browser"
            onTriggered: Qt.openUrlExternally("https://sourceforge.net/projects/gnuplot/files/gnuplot/")
        },
        Kirigami.Action {
            visible: root.showSettingsAction
            text: i18n("Open Settings")
            icon.name: "configure"
            onTriggered: root.openSettings()
        }
    ]
}
