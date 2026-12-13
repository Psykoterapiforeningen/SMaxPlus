import QtQuick
import QtQuick.Controls as Controls
import org.kde.kirigami as Kirigami
import dk.insanitysmp.smaxplus 1.0

// Work in the painted image rectangle, excluding letterboxing.
Item {
    id: overlay
    objectName: "plotTrace"
    required property NotebookDocument document
    required property string cellId
    required property int revision
    anchors.centerIn: parent
    width: parent.paintedWidth
    height: parent.paintedHeight
    visible: parent.status === Image.Ready

    Component.onCompleted: {
        // Available since Qt 6.8. Keep the last preview during asynchronous loads.
        if ("retainWhileLoading" in parent) parent.retainWhileLoading = true
    }

    readonly property var markers: {
        const version = revision
        return hover.hovered && document ? document.plotMarkers(cellId) : []
    }
    readonly property var point: {
        const version = revision
        if (!hover.hovered || !document || width <= 0 || height <= 0) return {}
        const cursor = hover.point.position
        let closest = null
        let distance = 10
        for (const marker of markers) {
            const d = Math.hypot(marker.u * width - cursor.x, marker.v * height - cursor.y)
            if (d < distance) {
                closest = marker
                distance = d
            }
        }
        return closest || document.tracePlot(cellId, cursor.x / width, cursor.y / height)
    }

    function kindLabel(kind) {
        switch (kind) {
        case "root": return i18n("Root")
        case "intersection": return i18n("Intersection")
        case "maximum": return i18n("Maximum")
        case "minimum": return i18n("Minimum")
        default: return ""
        }
    }

    HoverHandler {
        id: hover
        cursorShape: overlay.point.x !== undefined ? Qt.CrossCursor : Qt.ArrowCursor
    }

    Repeater {
        model: overlay.markers
        delegate: Rectangle {
            required property var modelData
            x: modelData.u * overlay.width - width / 2
            y: modelData.v * overlay.height - height / 2
            width: 8
            height: width
            radius: modelData.kind === "root" ? width / 2 : 1
            rotation: modelData.kind === "intersection" ? 45 : 0
            color: modelData.kind === "root" ? Kirigami.Theme.positiveTextColor
                 : modelData.kind === "intersection" ? Kirigami.Theme.neutralTextColor
                 : Kirigami.Theme.highlightColor
            border.color: Kirigami.Theme.backgroundColor
        }
    }

    Rectangle {
        id: dot
        visible: overlay.point.x !== undefined
        x: (overlay.point.u || 0) * overlay.width - width / 2
        y: (overlay.point.v || 0) * overlay.height - height / 2
        width: 11
        height: width
        radius: width / 2
        color: Kirigami.Theme.textColor
        border.color: Kirigami.Theme.backgroundColor
        border.width: 2
    }

    Controls.Label {
        visible: dot.visible
        x: Math.max(0, Math.min(overlay.width - width, dot.x + 14))
        y: dot.y >= height + 6 ? dot.y - height - 6 : dot.y + 16
        padding: Kirigami.Units.smallSpacing
        text: {
            const p = overlay.point
            if (p.x === undefined) return ""
            const kinds = p.kind ? overlay.markers.filter(m => m.u === p.u && m.v === p.v)
                                                   .map(m => overlay.kindLabel(m.kind)) : []
            const label = [...new Set(kinds)].join(" · ")
            return (label ? label + "\n" : "") + i18n("x ≈ %1   y ≈ %2",
                String(Number(p.x.toPrecision(5))), String(Number(p.y.toPrecision(5))))
        }
        background: Rectangle {
            radius: Kirigami.Units.cornerRadius
            color: Kirigami.Theme.backgroundColor
            border.color: Kirigami.Theme.disabledTextColor
        }
    }
}
