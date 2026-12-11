import QtQuick
import org.kde.kirigami as Kirigami

Item {
    id: toolbar

    property Component leadingContent
    property Component trailingContent
    property int groupSpacing: Kirigami.Units.smallSpacing
    readonly property real leadingNaturalWidth: contentNaturalWidth(leadingLoader.item)
    readonly property real trailingNaturalWidth: contentNaturalWidth(trailingLoader.item)
    readonly property real controlHeight: Math.max(contentControlHeight(leadingLoader.item),
                                                    contentControlHeight(trailingLoader.item))
    readonly property bool groupsFit: leadingNaturalWidth + trailingNaturalWidth + groupSpacing <= width
    readonly property real leadingAvailableWidth: groupsFit ? width - trailingNaturalWidth - groupSpacing : width

    implicitWidth: leadingNaturalWidth + trailingNaturalWidth + groupSpacing
    implicitHeight: groupsFit
                    ? Math.max(leadingLoader.implicitHeight, trailingLoader.implicitHeight)
                    : leadingLoader.implicitHeight + groupSpacing + trailingLoader.implicitHeight

    function contentNaturalWidth(contentItem) {
        if (!contentItem) {
            return 0
        }

        let totalWidth = 0
        let visibleCount = 0
        const contentSpacing = contentItem.spacing || 0
        const contentChildren = contentItem.children
        for (let i = 0; i < contentChildren.length; ++i) {
            const child = contentChildren[i]
            if (!child.visible) {
                continue
            }
            totalWidth += child.implicitWidth
            visibleCount++
        }
        return totalWidth + Math.max(0, visibleCount - 1) * contentSpacing
    }

    function contentControlHeight(contentItem) {
        if (!contentItem) {
            return 0
        }

        let maximumHeight = 0
        const contentChildren = contentItem.children
        for (let i = 0; i < contentChildren.length; ++i) {
            const child = contentChildren[i]
            if (child.visible) {
                maximumHeight = Math.max(maximumHeight, child.implicitHeight)
            }
        }
        return maximumHeight
    }

    Loader {
        id: leadingLoader
        sourceComponent: toolbar.leadingContent
        width: toolbar.leadingAvailableWidth
    }

    Loader {
        id: trailingLoader
        sourceComponent: toolbar.trailingContent
        x: Math.max(0, toolbar.width - width)
        y: toolbar.groupsFit ? 0 : leadingLoader.height + toolbar.groupSpacing
        width: Math.min(toolbar.trailingNaturalWidth, toolbar.width)
    }
}