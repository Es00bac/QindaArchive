// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// One background operation: title, phase, progress, current file, actions.
Tk.Box {
    id: row
    objectName: "jobRow"
    property var job: null
    property bool compact: false
    readonly property bool running: job && job.running
    padding: Tk.Theme.space.sm
    paddingLeft: Tk.Theme.space.md
    paddingRight: Tk.Theme.space.md
    color: "transparent"

    Tk.Flex {
        direction: Tk.Flex.Column
        gap: Tk.Theme.space.xs
        Tk.Flex {
            align: Tk.Flex.Center
            gap: Tk.Theme.space.sm
            Tk.Spinner { visible: row.running; running: row.running; size: Tk.Theme.size.icon }
            Tk.Icon {
                visible: !row.running
                name: !row.job ? "circle" : row.job.succeeded ? "circle-check" : row.job.state === "cancelled" ? "x" : "circle-alert"
                color: !row.job ? Tk.Theme.color.textMuted : row.job.succeeded ? Tk.Theme.color.success
                     : row.job.state === "cancelled" ? Tk.Theme.color.textMuted : Tk.Theme.color.danger
                size: Tk.Theme.size.icon
            }
            Tk.Label {
                text: row.job ? row.job.title : ""
                font.weight: Font.DemiBold
                Tk.Flex.shrink: 1
                Tk.Flex.minWidth: 0
            }
            Tk.Caption {
                Tk.Flex.grow: 1
                Tk.Flex.shrink: 1
                Tk.Flex.minWidth: 0
                text: !row.job ? "" : row.running
                      ? [row.job.phase, row.job.fraction >= 0 ? Math.round(row.job.fraction * 100) + "%" : "", row.job.rateText, row.job.elapsedText].filter(s => s.length > 0).join(" · ")
                      : row.job.succeeded ? ("Done" + (row.job.warnings.length > 0 ? " with " + row.job.warnings.length + " warning(s)" : ""))
                      : row.job.message
                color: row.job && row.job.state === "failed" ? Tk.Theme.color.danger : Tk.Theme.color.textMuted
            }
            Tk.Button {
                visible: row.running
                text: "Cancel"
                small: true
                variant: "ghost"
                onClicked: row.job.cancel()
            }
            Tk.Button {
                visible: row.job && row.job.succeeded && row.job.resultPath.length > 0 && row.job.kind !== "open" && row.job.kind !== "preview"
                text: row.job && (row.job.kind === "create" || row.job.kind === "convert") ? "Open" : "Show"
                small: true
                variant: "ghost"
                onClicked: row.job.kind === "create" || row.job.kind === "convert" ? App.open(row.job.resultPath) : App.openPath(row.job.resultPath)
            }
            Tk.IconButton {
                visible: row.job && !row.running && !row.compact
                iconName: "x"
                small: true
                tooltip: "Dismiss"
                onClicked: App.dismissJob(row.job)
            }
        }
        Tk.ProgressBar {
            visible: row.running
            indeterminate: !row.job || row.job.fraction < 0
            value: row.job && row.job.fraction >= 0 ? row.job.fraction : 0
            tooltip: "Progress"
        }
        Tk.Caption {
            visible: row.running && row.job.currentItem.length > 0
            text: row.job ? row.job.currentItem : ""
            elide: Text.ElideMiddle
        }
    }
}
