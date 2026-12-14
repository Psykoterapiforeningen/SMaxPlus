import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Dialog {
    id: dialog

    title: i18n("SMaxPlus Settings")
    standardButtons: Kirigami.Dialog.Close

    // Feedback for the "Clear now" action, which has no dialog of its own.
    property string luaCellFilesStatus: ""
    preferredWidth: Kirigami.Units.gridUnit * 38
    padding: Kirigami.Units.largeSpacing

    customFooterActions: [
        Kirigami.Action {
            text: i18n("Reset Defaults")
            icon.name: "edit-undo"
            onTriggered: AppSettings.resetToDefaults()
        },
        Kirigami.Action {
            text: i18n("Re-check Tools")
            icon.name: "view-refresh"
            onTriggered: AppSettings.refreshToolStatus()
        }
    ]

    Kirigami.FormLayout {
        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: i18n("Computer Algebra & Plotting Engines")
        }

        ToolInstallMessage {
            Kirigami.FormData.isSection: true
            Layout.fillWidth: true
            showSettingsAction: false
            // This banner is about the engines; the Lua Tooling section below asks
            // its own download questions.
            allowDownloadConsent: false
        }

        RowLayout {
            Kirigami.FormData.label: i18n("Maxima executable:")
            enabled: !ToolInstaller.busy
            Layout.fillWidth: true
            Controls.TextField {
                Layout.fillWidth: true
                text: AppSettings.maximaPath
                placeholderText: AppSettings.resolvedMaximaPath.length > 0
                                 ? AppSettings.resolvedMaximaPath
                                 : i18n("Auto-detect (maxima)")
                onEditingFinished: AppSettings.maximaPath = text
            }
            Kirigami.Icon {
                source: AppSettings.maximaAvailable ? "data-success" : "data-error"
                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                implicitHeight: Kirigami.Units.iconSizes.smallMedium
            }
        }

        RowLayout {
            Kirigami.FormData.label: i18n("Gnuplot executable:")
            enabled: !ToolInstaller.busy
            Layout.fillWidth: true
            Controls.TextField {
                Layout.fillWidth: true
                text: AppSettings.gnuplotPath
                placeholderText: AppSettings.resolvedGnuplotPath.length > 0
                                 ? AppSettings.resolvedGnuplotPath
                                 : i18n("Auto-detect (gnuplot)")
                onEditingFinished: AppSettings.gnuplotPath = text
            }
            Kirigami.Icon {
                source: AppSettings.gnuplotAvailable ? "data-success" : "data-warning"
                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                implicitHeight: Kirigami.Units.iconSizes.smallMedium
            }
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("LaTeX cells:")
            Layout.fillWidth: true
            text: i18n("Use pdflatex when installed")
            checked: AppSettings.usePdflatex
            onToggled: AppSettings.usePdflatex = checked
        }

        RowLayout {
            Kirigami.FormData.label: i18n("pdflatex executable:")
            Layout.fillWidth: true
            enabled: AppSettings.usePdflatex
            Controls.TextField {
                Layout.fillWidth: true
                text: AppSettings.pdflatexPath
                placeholderText: AppSettings.resolvedPdflatexPath.length > 0
                                 ? AppSettings.resolvedPdflatexPath
                                 : i18n("Auto-detect (pdflatex)")
                onEditingFinished: AppSettings.pdflatexPath = text
            }
            Kirigami.Icon {
                source: AppSettings.pdflatexAvailable ? "data-success" : "data-warning"
                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                implicitHeight: Kirigami.Units.iconSizes.smallMedium
            }
        }

        RowLayout {
            Kirigami.FormData.label: i18n("dvisvgm executable:")
            Layout.fillWidth: true
            enabled: AppSettings.usePdflatex
            Controls.TextField {
                Layout.fillWidth: true
                text: AppSettings.dvisvgmPath
                placeholderText: AppSettings.resolvedDvisvgmPath.length > 0
                                 ? AppSettings.resolvedDvisvgmPath
                                 : i18n("Auto-detect (dvisvgm)")
                onEditingFinished: AppSettings.dvisvgmPath = text
            }
            Kirigami.Icon {
                source: AppSettings.dvisvgmAvailable ? "data-success" : "data-warning"
                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                implicitHeight: Kirigami.Units.iconSizes.smallMedium
            }
        }

        RowLayout {
            Kirigami.FormData.label: i18n("Lua cell files:")
            Layout.fillWidth: true
            Controls.Label {
                Layout.fillWidth: true
                text: AppSettings.resolvedLuaCellFilesDirectory
                elide: Text.ElideMiddle
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
            }
            Controls.Button {
                text: i18n("Change…")
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Choose where Lua cells are written when you open them in an editor")
                onClicked: luaCellFilesFolderDialog.open()
            }
            Controls.Button {
                text: i18n("Clear now")
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.text: i18n("Delete leftover cell files; open notebooks keep theirs")
                onClicked: dialog.luaCellFilesStatus =
                           i18n("Leftover Lua cell directories removed: %1",
                                Workspace.clearLuaCellFiles())
            }
        }

        Controls.Label {
            Layout.fillWidth: true
            visible: dialog.luaCellFilesStatus.length > 0
            text: dialog.luaCellFilesStatus
            wrapMode: Text.WordWrap
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.disabledTextColor
        }

        RowLayout {
            Kirigami.FormData.label: i18n("Open Lua files with:")
            Layout.fillWidth: true
            Controls.TextField {
                Layout.fillWidth: true
                text: AppSettings.luaCellExternalEditorCommand
                placeholderText: i18n("System default, e.g. code %f")
                onEditingFinished: AppSettings.luaCellExternalEditorCommand = text
            }
        }

        FolderDialog {
            id: luaCellFilesFolderDialog
            title: i18n("Choose the Lua cell file directory")
            selectedFolder: "file://" + AppSettings.resolvedLuaCellFilesDirectory
            onAccepted: AppSettings.luaCellFilesDirectory =
                        selectedFolder.toString().replace(/^file:\/\//, "")
        }

        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: i18n("Lua Tooling")
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("Linting:")
            Layout.fillWidth: true
            text: i18n("Check Lua cells with luacheck while you edit")
            checked: AppSettings.luaLintEnabled
            onToggled: AppSettings.luaLintEnabled = checked
        }

        RowLayout {
            Kirigami.FormData.label: i18n("luacheck executable:")
            Layout.fillWidth: true
            enabled: !ToolInstaller.busy && AppSettings.luaLintEnabled
            Controls.TextField {
                Layout.fillWidth: true
                text: AppSettings.luacheckPath
                placeholderText: AppSettings.resolvedLuacheckPath.length > 0
                                 ? AppSettings.resolvedLuacheckPath
                                 : i18n("Auto-detect (luacheck)")
                onEditingFinished: AppSettings.luacheckPath = text
            }
            Kirigami.Icon {
                source: AppSettings.luacheckAvailable ? "data-success" : "data-warning"
                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                implicitHeight: Kirigami.Units.iconSizes.smallMedium
            }
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("Language server:")
            Layout.fillWidth: true
            text: i18n("Use lua-language-server for extra checks and completion")
            checked: AppSettings.luaLanguageServerEnabled
            onToggled: AppSettings.luaLanguageServerEnabled = checked
        }

        RowLayout {
            Kirigami.FormData.label: i18n("lua-language-server executable:")
            Layout.fillWidth: true
            enabled: !ToolInstaller.busy && AppSettings.luaLanguageServerEnabled
            Controls.TextField {
                Layout.fillWidth: true
                text: AppSettings.luaLanguageServerPath
                placeholderText: AppSettings.resolvedLuaLanguageServerPath.length > 0
                                 ? AppSettings.resolvedLuaLanguageServerPath
                                 : i18n("Auto-detect (lua-language-server)")
                onEditingFinished: AppSettings.luaLanguageServerPath = text
            }
            Kirigami.Icon {
                source: AppSettings.luaLanguageServerAvailable ? "data-success" : "data-warning"
                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                implicitHeight: Kirigami.Units.iconSizes.smallMedium
            }
        }

        RowLayout {
            Kirigami.FormData.label: i18n("selene executable (not used yet):")
            Layout.fillWidth: true
            enabled: !ToolInstaller.busy
            Controls.TextField {
                Layout.fillWidth: true
                text: AppSettings.selenePath
                placeholderText: AppSettings.resolvedSelenePath.length > 0
                                 ? AppSettings.resolvedSelenePath
                                 : i18n("Auto-detect (selene)")
                onEditingFinished: AppSettings.selenePath = text
            }
            Kirigami.Icon {
                source: AppSettings.seleneAvailable ? "data-success" : "data-warning"
                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                implicitHeight: Kirigami.Units.iconSizes.smallMedium
            }
        }

        RowLayout {
            Kirigami.FormData.label: i18n("Lua tools:")
            Layout.fillWidth: true
            // Installs whatever the enabled features need; the notebook banner
            // only knows about Maxima and Gnuplot.
            Controls.Button {
                objectName: "installMissingToolsButton"
                text: i18n("Install Missing Tools")
                icon.name: "download"
                enabled: !ToolInstaller.busy && !ToolInstaller.awaitingConfirmation
                onClicked: ToolInstaller.installMissing()
            }
            Controls.Button {
                objectName: "downloadToolsButton"
                visible: ToolInstaller.awaitingConfirmation
                text: i18n("Download and Install")
                icon.name: "download"
                onClicked: ToolInstaller.confirmDownloads()
            }
            Controls.Button {
                objectName: "declineDownloadButton"
                visible: ToolInstaller.awaitingConfirmation
                text: i18n("Not Now")
                icon.name: "dialog-cancel"
                onClicked: ToolInstaller.cancel()
            }
        }

        Controls.Label {
            Layout.fillWidth: true
            visible: ToolInstaller.activity.length > 0
            text: ToolInstaller.activity
            wrapMode: Text.WordWrap
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.disabledTextColor
        }

        // One row per tool that is missing, so a partly finished install says
        // which tool is still pending and why.
        ColumnLayout {
            objectName: "toolInstallProgress"
            Layout.fillWidth: true
            visible: ToolInstaller.progress.length > 0
            spacing: Kirigami.Units.smallSpacing

            Repeater {
                model: ToolInstaller.progress

                delegate: RowLayout {
                    id: stepRow
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 10
                        text: stepRow.modelData.name
                        elide: Text.ElideRight
                        font: Kirigami.Theme.smallFont
                    }
                    // Only a running download has a percentage worth showing.
                    Controls.ProgressBar {
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 3
                        visible: stepRow.modelData.state === "downloading"
                        from: 0
                        to: 100
                        value: stepRow.modelData.percent
                    }
                    Controls.Label {
                        Layout.fillWidth: true
                        text: stepRow.modelData.detail
                        wrapMode: Text.WordWrap
                        font: Kirigami.Theme.smallFont
                        color: stepRow.modelData.state === "failed" ? Kirigami.Theme.negativeTextColor
                               : stepRow.modelData.state === "installed" ? Kirigami.Theme.textColor
                               : Kirigami.Theme.disabledTextColor
                    }
                }
            }
        }

        Controls.Label {
            Layout.fillWidth: true
            visible: ToolInstaller.error.length > 0
            text: ToolInstaller.error
            wrapMode: Text.WordWrap
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.disabledTextColor
        }

        Controls.Label {
            Kirigami.FormData.label: i18n("Download folder:")
            Layout.fillWidth: true
            text: ToolInstaller.managedDirectory
            elide: Text.ElideMiddle
            font: Kirigami.Theme.smallFont
            color: Kirigami.Theme.disabledTextColor
        }


        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: i18n("Engine Numerics")
        }

        Controls.SpinBox {
            Kirigami.FormData.label: i18n("Floating-point precision:")
            from: 4
            to: 64
            editable: true
            value: AppSettings.numericPrecision
            onValueModified: AppSettings.numericPrecision = value
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("Numeric evaluation:")
            Layout.fillWidth: true
            text: i18n("Prefer floating-point approximations (numer: true)")
            checked: AppSettings.preferFloatOutput
            onToggled: AppSettings.preferFloatOutput = checked
        }

        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: i18n("Notebook Recovery")
        }

        Controls.SpinBox {
            Kirigami.FormData.label: i18n("Autosave interval (seconds):")
            from: 0
            to: 3600
            editable: true
            value: AppSettings.autosaveSeconds
            onValueModified: AppSettings.autosaveSeconds = value
        }

        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: i18n("Keep a local recovery copy of each changed notebook. Set to 0 to turn off autosave. Use Save to update the original file.")
        }

        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: i18n("Appearance & Plotting")
        }

        ColumnLayout {
            Kirigami.FormData.label: i18n("Interface style:")
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Controls.ComboBox {
                readonly property var ids: ["breeze", "fusion"]
                model: [i18n("Breeze"), i18n("Fusion")]
                currentIndex: Math.max(0, ids.indexOf(AppSettings.uiStyle))
                onActivated: (idx) => AppSettings.uiStyle = ids[idx]
            }

            Controls.Label {
                Layout.fillWidth: true
                visible: AppSettings.uiStyle !== AppSettings.activeUiStyle
                         || (AppSettings.uiStyle === "breeze" && !AppSettings.breezeStyleAvailable)
                text: AppSettings.uiStyle !== AppSettings.activeUiStyle
                      ? i18n("Restart SMaxPlus to apply the new interface style.")
                      : i18n("Breeze style is not installed on this system; using Fusion instead.")
                font: Kirigami.Theme.smallFont
                color: Kirigami.Theme.disabledTextColor
                wrapMode: Text.WordWrap
            }
        }

        Controls.ComboBox {
            Kirigami.FormData.label: i18n("Color scheme:")
            readonly property var ids: ["system", "light", "dark"]
            model: [i18n("System"), i18n("Light"), i18n("Dark")]
            currentIndex: Math.max(0, ids.indexOf(AppSettings.colorScheme))
            onActivated: (idx) => AppSettings.colorScheme = ids[idx]
        }

        Controls.SpinBox {
            Kirigami.FormData.label: i18n("Editor font size (pt):")
            from: 8
            to: 28
            editable: true
            value: AppSettings.editorFontSize
            onValueModified: AppSettings.editorFontSize = value
        }

        Controls.ComboBox {
            Kirigami.FormData.label: i18n("Default math output:")
            readonly property var ids: ["math2d", "unicode2d", "linear", "latex", "maxima"]
            model: [i18n("2D Math"), i18n("2D Text"), i18n("Linear"), i18n("LaTeX"), i18n("Maxima")]
            currentIndex: Math.max(0, ids.indexOf(AppSettings.defaultOutputView))
            onActivated: (idx) => AppSettings.defaultOutputView = ids[idx]
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("Symbol formatting:")
            Layout.fillWidth: true
            text: i18n("Format Maxima symbols (e.g. %pi → π) in 2D text and plots")
            checked: AppSettings.formatMaximaSymbols
            onToggled: AppSettings.formatMaximaSymbols = checked
        }

        Controls.ComboBox {
            Kirigami.FormData.label: i18n("Editor plot styling:")
            readonly property var styleIds: ["breeze", "breeze_light", "breeze_dark", "gnuplot"]
            model: [
                i18n("System Theme"),
                i18n("Light"),
                i18n("Dark"),
                i18n("Classic Gnuplot")
            ]
            currentIndex: Math.max(0, styleIds.indexOf(AppSettings.defaultPlotStyle))
            onActivated: (idx) => AppSettings.defaultPlotStyle = styleIds[idx]
        }

        Controls.ComboBox {
            Kirigami.FormData.label: i18n("Export plot styling:")
            readonly property var styleIds: ["gnuplot", "breeze", "breeze_light", "breeze_dark"]
            model: [
                i18n("Classic Gnuplot"),
                i18n("System Theme"),
                i18n("Light"),
                i18n("Dark")
            ]
            currentIndex: Math.max(0, styleIds.indexOf(AppSettings.defaultExportPlotStyle))
            onActivated: (idx) => AppSettings.defaultExportPlotStyle = styleIds[idx]
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("Inspector:")
            Layout.fillWidth: true
            text: i18n("Automatically re-render plots when configuration changes")
            checked: AppSettings.plotConfigAutoUpdate
            onToggled: AppSettings.plotConfigAutoUpdate = checked
        }

        RowLayout {
            Kirigami.FormData.label: i18n("Default plot size (px):")
            spacing: Kirigami.Units.smallSpacing
            Controls.SpinBox {
                from: 320
                to: 2400
                stepSize: 40
                editable: true
                value: AppSettings.plotWidth
                onValueModified: AppSettings.plotWidth = value
            }
            Controls.Label { text: "×" }
            Controls.SpinBox {
                from: 200
                to: 1600
                stepSize: 40
                editable: true
                value: AppSettings.plotHeight
                onValueModified: AppSettings.plotHeight = value
            }
        }

        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: i18n("Editor Assistance")
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("Autocompletion:")
            Layout.fillWidth: true
            text: i18n("Show inline ghost-text suggestions in Math cells (Tab to accept)")
            checked: AppSettings.inlineCompletionEnabled
            onToggled: AppSettings.inlineCompletionEnabled = checked
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("Parameter hints:")
            Layout.fillWidth: true
            text: i18n("Show function parameter hints inside parentheses")
            checked: AppSettings.parameterHintsEnabled
            onToggled: AppSettings.parameterHintsEnabled = checked
        }

        Controls.ComboBox {
            Kirigami.FormData.label: i18n("Function completion inserts:")
            readonly property var ids: ["name", "parens", "params"]
            model: [
                i18n("Name only (integrate)"),
                i18n("Name with parentheses (integrate())"),
                i18n("Name with parameter names (integrate(expr, x))")
            ]
            currentIndex: Math.max(0, ids.indexOf(AppSettings.completionInsertMode))
            onActivated: (idx) => AppSettings.completionInsertMode = ids[idx]
        }

        Controls.SpinBox {
            Kirigami.FormData.label: i18n("Minimum prefix length:")
            from: 1
            to: 4
            editable: true
            value: AppSettings.completionMinPrefixLength
            onValueModified: AppSettings.completionMinPrefixLength = value
        }

        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: i18n("AI / MCP Server")
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("MCP server:")
            Layout.fillWidth: true
            text: i18n("Enable local MCP server (allows AI clients to manage open notebooks)")
            checked: AppSettings.mcpEnabled
            onToggled: AppSettings.mcpEnabled = checked
        }

        Controls.CheckBox {
            Kirigami.FormData.label: i18n("Settings access:")
            Layout.fillWidth: true
            text: i18n("Allow MCP clients to change preferences (tool paths remain read-only)")
            enabled: AppSettings.mcpEnabled
            checked: AppSettings.mcpAllowSettingsChanges
            onToggled: AppSettings.mcpAllowSettingsChanges = checked
        }

        RowLayout {
            Kirigami.FormData.label: i18n("Status:")
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Icon {
                source: McpServer.clientConnected
                        ? "network-connect"
                        : (McpServer.listening ? "data-success"
                           : (AppSettings.mcpEnabled ? "data-warning" : "data-information"))
                implicitWidth: Kirigami.Units.iconSizes.smallMedium
                implicitHeight: Kirigami.Units.iconSizes.smallMedium
            }

            Controls.Label {
                Layout.fillWidth: true
                text: McpServer.statusText
                wrapMode: Text.WordWrap
            }
        }

        ColumnLayout {
            Kirigami.FormData.label: i18n("Client configuration:")
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Controls.TextArea {
                Layout.fillWidth: true
                readOnly: true
                selectByMouse: true
                font.family: Kirigami.Theme.fixedWidthFont.family
                font.pointSize: Math.max(8, AppSettings.editorFontSize - 2)
                text: McpServer.clientConfigSnippet
                wrapMode: TextEdit.WrapAnywhere
            }

            Controls.Button {
                text: i18n("Copy Client Config")
                icon.name: "edit-copy"
                onClicked: Workspace.copyToClipboard(McpServer.clientConfigSnippet)
            }
        }
    }
}
