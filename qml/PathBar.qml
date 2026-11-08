// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Location inside the archive as clickable segments. When the path is wider
// than the bar, the deepest segments stay visible.
// AGENT-NOTE: Tk.BreadcrumbBar (qindatk r19) sizes segments from caption
// metrics while drawing body text, which truncates short names; these
// segments are real Tk.Buttons measured by their own labels.
Item {
    id: bar
    objectName: "pathBar"
    property var path: []                 // [{id, label}]
    signal navigateRequested(string id)
    implicitHeight: Tk.Theme.size.control
    clip: true
    Accessible.role: Accessible.ToolBar
    Accessible.name: "Location inside the archive"

    Tk.Flex {
        id: row
        x: Math.min(0, bar.width - implicitWidth)
        height: bar.height
        align: Tk.Flex.Center
        gap: Tk.Theme.space.xs
        Repeater {
            model: bar.path
            delegate: Tk.Flex {
                id: segment
                required property var modelData
                required property int index
                align: Tk.Flex.Center
                gap: Tk.Theme.space.xs
                Tk.Icon {
                    visible: segment.index > 0
                    name: "chevron-right"
                    size: Tk.Theme.size.iconSm
                    color: Tk.Theme.color.textMuted
                }
                Tk.Button {
                    objectName: "pathSegment_" + segment.modelData.id
                    text: segment.modelData.label
                    iconName: segment.index === 0 ? "archive" : ""
                    small: true
                    variant: segment.index === bar.path.length - 1 ? "default" : "ghost"
                    tooltip: segment.index === 0 ? "Top of the archive" : segment.modelData.id
                    onClicked: bar.navigateRequested(segment.modelData.id)
                }
            }
        }
    }
}
