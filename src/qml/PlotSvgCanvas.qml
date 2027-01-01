import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

Rectangle {
    id: canvas

    property NotebookDocument document: null
    property string cellId: ""
    property string svgPath: ""
    property int revision: 0
    property int effectivePlotWidth: 640
    property int effectivePlotHeight: 480
    property color canvasColor: "#ffffff"
    property bool enableTrace: true

    radius: Kirigami.Units.cornerRadius
    color: canvasColor
    border.width: 1
    border.color: Kirigami.Theme.disabledTextColor

    Image {
        id: svgImage
        anchors.fill: parent
        anchors.margins: Kirigami.Units.smallSpacing
        fillMode: Image.PreserveAspectFit
        cache: true
        asynchronous: true
        smooth: true

        readonly property int desiredSourceWidth: Math.max(canvas.effectivePlotWidth, Math.round(width * Screen.devicePixelRatio))
        property int debouncedSourceWidth: canvas.effectivePlotWidth

        onDesiredSourceWidthChanged: resizeTimer.restart()

        Timer {
            id: resizeTimer
            interval: 120
            repeat: false
            onTriggered: svgImage.debouncedSourceWidth = svgImage.desiredSourceWidth
        }

        PlotTraceOverlay {
            visible: canvas.enableTrace
            document: canvas.document
            cellId: canvas.cellId
            revision: canvas.revision
        }

        sourceSize.width: debouncedSourceWidth
        source: visible && canvas.svgPath.length > 0
                ? ((canvas.svgPath.startsWith("/") ? "file://" : "file:///") + canvas.svgPath + "?v=" + canvas.revision)
                : ""
    }

    Controls.Label {
        anchors.centerIn: parent
        visible: svgImage.status === Image.Error
        color: Kirigami.Theme.negativeTextColor
        text: i18n("Failed to load plot image.")
    }
}
