import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Item {
    id: root

    property NotebookDocument document: null
    property string selectedCategory: "All"
    property string selectedTopic: ""
    property var detailEntry: null
    property var searchResults: []
    property bool completed: false

    signal insertSnippet(string snippet)
    signal tryExample(string maximaExpr)

    function sessionVars() {
        return root.document ? root.document.variables : []
    }

    function sessionFuncs() {
        return root.document ? root.document.functions : []
    }

    function sessionSyms() {
        return root.document ? root.document.sessionSymbols : []
    }

    function refreshSearch() {
        root.searchResults = MaximaRef.searchReference(
            searchField.text,
            root.selectedCategory,
            root.sessionVars(),
            root.sessionFuncs(),
            root.sessionSyms(),
            120
        )
    }

    function openTopic(topicName) {
        const t = (topicName || "").trim()
        if (t.length === 0) {
            root.selectedTopic = ""
            root.detailEntry = null
            root.refreshSearch()
            return
        }
        root.selectedTopic = t
        root.detailEntry = MaximaRef.lookupEntry(t, root.sessionVars(), root.sessionFuncs())
        MaximaRef.fetchManualEntry(t)
    }

    function refreshDocument() {
        root.refreshSearch()
        if (root.selectedTopic.length > 0) {
            root.detailEntry = MaximaRef.lookupEntry(root.selectedTopic, root.sessionVars(), root.sessionFuncs())
        }
    }

    function applyWorkspaceRequest() {
        if (!root.completed || !Workspace.consumeReferenceRequest()) return
        const q = (Workspace.referenceQuery || "").trim()
        if (q.length === 0) {
            root.selectedTopic = ""
            root.detailEntry = null
            root.refreshSearch()
            searchField.forceActiveFocus()
            return
        }
        searchField.text = q
        root.selectedCategory = "All"
        root.refreshSearch()
        if (Workspace.referenceExact) {
            root.openTopic(q)
        } else {
            root.selectedTopic = ""
            root.detailEntry = null
        }
    }

    function insertTextForEntry(entry) {
        if (!entry || !entry.name) return ""
        if (entry.kind === "function") {
            const mode = AppSettings.completionInsertMode
            if (mode === "name") return entry.name
            if (mode === "params" && entry.params && entry.params.length > 0) {
                return entry.name + "(" + entry.params.join(", ") + ")"
            }
            return entry.name + "()"
        }
        return entry.name
    }

    function kindLabel(kind) {
        if (kind === "function") return i18n("Function")
        if (kind === "constant") return i18n("Constant")
        if (kind === "variable") return i18n("Variable")
        if (kind === "keyword") return i18n("Keyword")
        return i18n("Symbol")
    }

    function categoryLabel(cat) {
        if (cat === "All") return i18n("All")
        if (cat === "Session") return i18n("Session")
        if (cat === "Calculus") return i18n("Calculus")
        if (cat === "Algebra") return i18n("Algebra")
        if (cat === "Simplification") return i18n("Simplification")
        if (cat === "Matrices") return i18n("Matrices")
        if (cat === "Functions") return i18n("Functions")
        if (cat === "Plotting") return i18n("Plotting")
        if (cat === "Programming") return i18n("Programming")
        if (cat === "Constants") return i18n("Constants")
        return cat
    }

    Component.onCompleted: {
        completed = true
        refreshDocument()
        applyWorkspaceRequest()
    }

    onDocumentChanged: {
        if (completed) refreshDocument()
    }

    Connections {
        target: Workspace
        function onReferenceRequested() { root.applyWorkspaceRequest() }
    }

    Connections {
        target: MaximaRef
        function onIndexedSymbolsChanged() { root.refreshSearch() }
    }

    Connections {
        target: root.document
        ignoreUnknownSignals: true
        function onSymbolsChanged() { root.refreshDocument() }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Kirigami.Units.smallSpacing
        spacing: Kirigami.Units.smallSpacing

        // Search input bar
        Kirigami.SearchField {
            id: searchField
            Layout.fillWidth: true
            placeholderText: i18n("Search Maxima reference (e.g. integrate, solve)…")
            onTextChanged: {
                if (root.selectedTopic.length > 0 && text.trim().toLowerCase() !== root.selectedTopic.toLowerCase()) {
                    root.selectedTopic = ""
                    root.detailEntry = null
                }
                root.refreshSearch()
            }
            onAccepted: {
                const q = text.trim()
                if (q.length > 0) {
                    if (root.searchResults.length > 0 && root.searchResults[0].name.toLowerCase() === q.toLowerCase()) {
                        root.openTopic(root.searchResults[0].name)
                    } else {
                        root.openTopic(q)
                    }
                }
            }
        }

        Controls.ButtonGroup { id: categoryButtons }

        // Category filter chips (visible in browse/search mode)
        Flickable {
            id: catFlick
            visible: root.selectedTopic.length === 0
            Layout.fillWidth: true
            implicitHeight: catRow.implicitHeight
                           + (catRow.implicitWidth > width ? categoryScrollBar.implicitHeight : 0)
            contentWidth: catRow.implicitWidth
            contentHeight: catRow.implicitHeight
            flickableDirection: Flickable.HorizontalFlick
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Controls.ScrollBar.horizontal: Controls.ScrollBar {
                id: categoryScrollBar
                policy: Controls.ScrollBar.AsNeeded
            }

            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: (event) => {
                    const delta = event.angleDelta.x !== 0 ? event.angleDelta.x : event.angleDelta.y
                    const maxX = Math.max(0, catFlick.contentWidth - catFlick.width)
                    if (maxX <= 0) {
                        event.accepted = false
                        return
                    }
                    catFlick.contentX = Math.max(0, Math.min(maxX, catFlick.contentX - delta * 0.5))
                    event.accepted = true
                }
            }

            Row {
                id: catRow
                spacing: 4

                Repeater {
                    model: MaximaRef.categories
                    delegate: Controls.ToolButton {
                        required property string modelData
                        text: root.categoryLabel(modelData)
                        checkable: true
                        Controls.ButtonGroup.group: categoryButtons
                        checked: root.selectedCategory === modelData
                        font: Kirigami.Theme.smallFont
                        topPadding: 2
                        bottomPadding: 2
                        leftPadding: 6
                        rightPadding: 6
                        onClicked: {
                            root.selectedCategory = modelData
                            root.refreshSearch()
                        }
                    }
                }
            }
        }

        // BROWSE / SEARCH RESULTS MODE
        ColumnLayout {
            visible: root.selectedTopic.length === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                Controls.Label {
                    Layout.fillWidth: true
                    text: i18np("%1 topic", "%1 topics", root.searchResults.length)
                          + (MaximaRef.indexedSymbolCount > 0 ? i18n(" · %1 Maxima symbols indexed", MaximaRef.indexedSymbolCount) : "")
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                    elide: Text.ElideRight
                }
            }

            // Direct Maxima manual lookup button when user typed a custom query
            Controls.ItemDelegate {
                Layout.fillWidth: true
                visible: searchField.text.trim().length > 0
                         && (root.searchResults.length === 0
                             || root.searchResults[0].name.toLowerCase() !== searchField.text.trim().toLowerCase())
                onClicked: root.openTopic(searchField.text.trim())
                contentItem: RowLayout {
                    spacing: Kirigami.Units.smallSpacing
                    Kirigami.Icon {
                        source: "help-contents"
                        implicitWidth: Kirigami.Units.iconSizes.small
                        implicitHeight: Kirigami.Units.iconSizes.small
                    }
                    Controls.Label {
                        Layout.fillWidth: true
                        text: i18n("Look up \"%1\" in Maxima manual", searchField.text.trim())
                        font.bold: true
                        color: Kirigami.Theme.highlightColor
                        elide: Text.ElideRight
                    }
                }
            }

            ListView {
                id: resultsList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: root.searchResults
                spacing: 2

                Controls.ScrollBar.vertical: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }

                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.largeSpacing * 2
                    visible: resultsList.count === 0
                    icon.name: "edit-find"
                    text: i18n("No matching topics")
                    explanation: i18n("Press Enter to query the local Maxima manual directly.")
                }

                delegate: Controls.ItemDelegate {
                    id: resItem
                    required property var modelData
                    width: resultsList.width
                    onClicked: root.openTopic(modelData.name)

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.smallSpacing

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6

                                Controls.Label {
                                    text: resItem.modelData.name
                                    font.family: Kirigami.Theme.fixedWidthFont.family
                                    font.bold: true
                                    color: resItem.modelData.source === "session"
                                           ? Kirigami.Theme.positiveTextColor
                                           : Kirigami.Theme.highlightColor
                                }

                                Controls.Label {
                                    text: resItem.modelData.category ? root.categoryLabel(resItem.modelData.category) : ""
                                    font.pointSize: Math.max(8, Kirigami.Theme.smallFont.pointSize - 1)
                                    color: Kirigami.Theme.disabledTextColor
                                    elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                            }

                            Controls.Label {
                                Layout.fillWidth: true
                                text: resItem.modelData.summary || ""
                                font: Kirigami.Theme.smallFont
                                color: Kirigami.Theme.textColor
                                elide: Text.ElideRight
                                maximumLineCount: 1
                            }
                        }

                        Controls.ToolButton {
                            implicitWidth: 24
                            implicitHeight: 24
                            padding: 0
                            icon.name: "list-add"
                            icon.width: 14
                            icon.height: 14
                            display: Controls.AbstractButton.IconOnly
                            flat: true
                            Accessible.name: Controls.ToolTip.text
                            Controls.ToolTip.visible: hovered || activeFocus
                            Controls.ToolTip.text: i18n("Insert into active Math cell")
                            onClicked: {
                                const entry = MaximaRef.lookupEntry(resItem.modelData.name, root.sessionVars(), root.sessionFuncs())
                                root.insertSnippet(root.insertTextForEntry(entry))
                            }
                        }
                    }
                }
            }
        }

        // TOPIC DETAIL MODE
        Controls.ScrollView {
            id: detailScrollView
            visible: root.selectedTopic.length > 0 && root.detailEntry !== null
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: -1
            Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff

            ColumnLayout {
                width: detailScrollView.availableWidth
                spacing: Kirigami.Units.mediumSpacing

                // Top navigation & title bar
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    Controls.ToolButton {
                        icon.name: "go-previous"
                        display: Controls.AbstractButton.IconOnly
                        Accessible.name: Controls.ToolTip.text
                        Controls.ToolTip.visible: hovered || activeFocus
                        Controls.ToolTip.text: i18n("Back to reference list")
                        onClicked: {
                            root.selectedTopic = ""
                            root.detailEntry = null
                            root.refreshSearch()
                        }
                    }

                    Controls.Label {
                        Layout.fillWidth: true
                        text: root.detailEntry ? root.detailEntry.name : ""
                        font.family: Kirigami.Theme.fixedWidthFont.family
                        font.bold: true
                        font.pointSize: AppSettings.editorFontSize + 2
                        color: Kirigami.Theme.highlightColor
                        elide: Text.ElideRight
                    }

                    Controls.ToolButton {
                        icon.name: "list-add"
                        text: i18n("Insert")
                        display: Controls.AbstractButton.TextBesideIcon
                        font: Kirigami.Theme.smallFont
                        onClicked: root.insertSnippet(root.insertTextForEntry(root.detailEntry))
                    }
                }

                // Kind & Category metadata
                Controls.Label {
                    Layout.fillWidth: true
                    text: root.detailEntry
                          ? (root.kindLabel(root.detailEntry.kind) + " · " + (root.detailEntry.category ? root.categoryLabel(root.detailEntry.category) : i18n("Maxima")))
                          : ""
                    font: Kirigami.Theme.smallFont
                    color: Kirigami.Theme.disabledTextColor
                }

                // Signatures box
                Rectangle {
                    Layout.fillWidth: true
                    visible: Boolean(root.detailEntry && root.detailEntry.signatures && root.detailEntry.signatures.length > 0)
                    implicitHeight: sigCol.implicitHeight + Kirigami.Units.smallSpacing * 2
                    radius: Kirigami.Units.cornerRadius
                    color: Kirigami.Theme.alternateBackgroundColor
                    border.width: 1
                    border.color: Qt.rgba(Kirigami.Theme.disabledTextColor.r, Kirigami.Theme.disabledTextColor.g, Kirigami.Theme.disabledTextColor.b, 0.35)

                    ColumnLayout {
                        id: sigCol
                        anchors.fill: parent
                        anchors.margins: Kirigami.Units.smallSpacing
                        spacing: 2

                        Repeater {
                            model: root.detailEntry ? (root.detailEntry.signatures || []) : []
                            delegate: Controls.Label {
                                required property string modelData
                                Layout.fillWidth: true
                                text: modelData
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                                wrapMode: Text.Wrap
                                color: Kirigami.Theme.textColor
                            }
                        }
                    }
                }

                // Summary & Details
                Controls.Label {
                    Layout.fillWidth: true
                    visible: Boolean(root.detailEntry && root.detailEntry.summary && root.detailEntry.summary.length > 0)
                    text: root.detailEntry ? root.detailEntry.summary : ""
                    wrapMode: Text.WordWrap
                    font.bold: true
                }

                Controls.Label {
                    Layout.fillWidth: true
                    visible: Boolean(root.detailEntry && root.detailEntry.details && root.detailEntry.details.length > 0
                             && root.detailEntry.details !== root.detailEntry.summary)
                    text: root.detailEntry ? root.detailEntry.details : ""
                    wrapMode: Text.WordWrap
                    font.family: (root.detailEntry && root.detailEntry.source === "session")
                                 ? Kirigami.Theme.fixedWidthFont.family
                                 : Kirigami.Theme.defaultFont.family
                    color: Kirigami.Theme.textColor
                }

                // Runnable examples
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: Boolean(root.detailEntry && root.detailEntry.examples && root.detailEntry.examples.length > 0)
                    spacing: Kirigami.Units.smallSpacing

                    Kirigami.Heading {
                        level: 5
                        text: i18n("Examples")
                    }

                    Repeater {
                        model: root.detailEntry ? (root.detailEntry.examples || []) : []
                        delegate: Rectangle {
                            id: exCard
                            required property string modelData
                            Layout.fillWidth: true
                            implicitHeight: exCol.implicitHeight + Kirigami.Units.smallSpacing * 2
                            radius: Kirigami.Units.cornerRadius
                            color: Kirigami.Theme.alternateBackgroundColor
                            border.width: 1
                            border.color: Qt.rgba(Kirigami.Theme.disabledTextColor.r, Kirigami.Theme.disabledTextColor.g, Kirigami.Theme.disabledTextColor.b, 0.3)

                            ColumnLayout {
                                id: exCol
                                anchors.fill: parent
                                anchors.margins: Kirigami.Units.smallSpacing
                                spacing: 4

                                Controls.Label {
                                    Layout.fillWidth: true
                                    text: exCard.modelData
                                    font.family: Kirigami.Theme.fixedWidthFont.family
                                    font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                                    wrapMode: Text.Wrap
                                    color: Kirigami.Theme.textColor
                                }

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Item { Layout.fillWidth: true }
                                    Controls.ToolButton {
                                        icon.name: "list-add"
                                        text: i18n("Insert")
                                        display: Controls.AbstractButton.TextBesideIcon
                                        font: Kirigami.Theme.smallFont
                                        onClicked: root.insertSnippet(exCard.modelData)
                                    }
                                    Controls.ToolButton {
                                        icon.name: "media-playback-start"
                                        text: i18n("Try")
                                        display: Controls.AbstractButton.TextBesideIcon
                                        font: Kirigami.Theme.smallFont
                                        enabled: AppSettings.maximaAvailable
                                        onClicked: root.tryExample(exCard.modelData)
                                    }
                                }
                            }
                        }
                    }
                }

                // See also chips
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: Boolean(root.detailEntry && root.detailEntry.seeAlso && root.detailEntry.seeAlso.length > 0)
                    spacing: 4

                    Kirigami.Heading {
                        level: 5
                        text: i18n("See Also")
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: 4

                        Repeater {
                            model: root.detailEntry ? (root.detailEntry.seeAlso || []) : []
                            delegate: Controls.ToolButton {
                                required property string modelData
                                text: modelData
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                font.pointSize: Math.max(9, AppSettings.editorFontSize - 1)
                                topPadding: 2
                                bottomPadding: 2
                                leftPadding: 6
                                rightPadding: 6
                                onClicked: root.openTopic(modelData)
                            }
                        }
                    }
                }

                Kirigami.Separator { Layout.fillWidth: true }

                // Live Maxima Manual (describe) section
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing

                    RowLayout {
                        Layout.fillWidth: true
                        Kirigami.Heading {
                            Layout.fillWidth: true
                            level: 5
                            text: i18n("Maxima Manual")
                        }
                        Controls.BusyIndicator {
                            visible: MaximaRef.manualLoading
                            running: MaximaRef.manualLoading
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: Kirigami.Units.iconSizes.small
                        }
                        Controls.ToolButton {
                            icon.name: "globe"
                            text: i18n("Online")
                            display: Controls.AbstractButton.TextBesideIcon
                            font: Kirigami.Theme.smallFont
                            Controls.ToolTip.visible: hovered
                            Controls.ToolTip.text: i18n("Open official Maxima Reference Manual in browser")
                            onClicked: Qt.openUrlExternally("https://maxima.sourceforge.io/docs/manual/maxima_toc.html")
                        }
                    }

                    Controls.Label {
                        Layout.fillWidth: true
                        visible: !MaximaRef.manualLoading
                                 && MaximaRef.currentManualTopic.toLowerCase() === root.selectedTopic.toLowerCase()
                                 && MaximaRef.currentManualError.length > 0
                        text: MaximaRef.currentManualError
                        font: Kirigami.Theme.smallFont
                        color: Kirigami.Theme.disabledTextColor
                        wrapMode: Text.WordWrap
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: !MaximaRef.manualLoading
                                 && MaximaRef.currentManualTopic.toLowerCase() === root.selectedTopic.toLowerCase()
                                 && MaximaRef.currentManualBlocks.length > 0
                        spacing: Kirigami.Units.smallSpacing

                        Repeater {
                            model: MaximaRef.currentManualBlocks
                            delegate: Loader {
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true
                                sourceComponent: {
                                    if (modelData.type === "heading") return manualHeadingComp
                                    if (modelData.type === "signature") return manualSignatureComp
                                    if (modelData.type === "code") return manualCodeComp
                                    return manualParagraphComp
                                }
                                onLoaded: {
                                    if (item) {
                                        item.blockText = modelData.text || ""
                                        item.isFirst = (index === 0)
                                    }
                                }
                            }
                        }
                    }

                    Component {
                        id: manualHeadingComp
                        ColumnLayout {
                            id: headCol
                            property string blockText: ""
                            property bool isFirst: false
                            spacing: 4
                            Kirigami.Separator {
                                Layout.fillWidth: true
                                Layout.topMargin: Kirigami.Units.smallSpacing
                                visible: !headCol.isFirst
                            }
                            Controls.Label {
                                Layout.fillWidth: true
                                text: headCol.blockText
                                font.bold: true
                                color: Kirigami.Theme.highlightColor
                                wrapMode: Text.WordWrap
                            }
                        }
                    }

                    Component {
                        id: manualSignatureComp
                        Rectangle {
                            id: sigBox
                            property string blockText: ""
                            property bool isFirst: false
                            implicitHeight: sigLbl.implicitHeight + Kirigami.Units.smallSpacing * 1.5
                            radius: Kirigami.Units.cornerRadius
                            color: Kirigami.Theme.alternateBackgroundColor
                            border.width: 1
                            border.color: Qt.rgba(Kirigami.Theme.highlightColor.r,
                                                  Kirigami.Theme.highlightColor.g,
                                                  Kirigami.Theme.highlightColor.b, 0.35)

                            Controls.Label {
                                id: sigLbl
                                anchors.fill: parent
                                anchors.margins: Kirigami.Units.smallSpacing * 0.75
                                text: sigBox.blockText
                                font.family: Kirigami.Theme.fixedWidthFont.family
                                font.pointSize: Math.max(8, AppSettings.editorFontSize - 1)
                                wrapMode: Text.Wrap
                                color: Kirigami.Theme.textColor
                            }
                        }
                    }

                    Component {
                        id: manualParagraphComp
                        Controls.Label {
                            property string blockText: ""
                            property bool isFirst: false
                            text: blockText
                            textFormat: Text.RichText
                            wrapMode: Text.WordWrap
                            color: Kirigami.Theme.textColor
                            font.pointSize: Math.max(9, Kirigami.Theme.defaultFont.pointSize)
                            lineHeight: 1.25
                        }
                    }

                    Component {
                        id: manualCodeComp
                        Rectangle {
                            id: codeBox
                            property string blockText: ""
                            property bool isFirst: false
                            implicitHeight: Math.min(Kirigami.Units.gridUnit * 18, codeText.implicitHeight + Kirigami.Units.smallSpacing * 2)
                            radius: Kirigami.Units.cornerRadius
                            color: Kirigami.Theme.alternateBackgroundColor
                            border.width: 1
                            border.color: Qt.rgba(Kirigami.Theme.disabledTextColor.r,
                                                  Kirigami.Theme.disabledTextColor.g,
                                                  Kirigami.Theme.disabledTextColor.b, 0.3)

                            Flickable {
                                anchors.fill: parent
                                anchors.margins: Kirigami.Units.smallSpacing * 0.5
                                contentWidth: codeText.implicitWidth + Kirigami.Units.smallSpacing
                                contentHeight: codeText.implicitHeight + Kirigami.Units.smallSpacing
                                clip: true
                                boundsBehavior: Flickable.StopAtBounds

                                Controls.TextArea {
                                    id: codeText
                                    readOnly: true
                                    selectByMouse: true
                                    wrapMode: TextEdit.NoWrap
                                    text: codeBox.blockText
                                    font.family: Kirigami.Theme.fixedWidthFont.family
                                    font.pointSize: Math.max(8, AppSettings.editorFontSize - 1)
                                    color: Kirigami.Theme.textColor
                                    background: null
                                    padding: Kirigami.Units.smallSpacing * 0.5
                                }

                                Controls.ScrollBar.horizontal: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
                                Controls.ScrollBar.vertical: Controls.ScrollBar { policy: Controls.ScrollBar.AsNeeded }
                            }
                        }
                    }
                }
            }
        }
    }
}
