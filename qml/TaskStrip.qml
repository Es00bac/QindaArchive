// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Running operations above the status bar (archive opening is shown in the
// archive view instead). Finished work leaves the strip; failures surface
// as toasts and stay in the Tasks list.
Tk.Box {
    id: strip
    objectName: "taskStrip"
    readonly property var running: App.jobs.filter(j => j.running && j.kind !== "open")
    visible: running.length > 0
    color: Tk.Theme.color.panelAlt
    borderTop: Tk.Theme.size.border
    borderColor: Tk.Theme.color.divider
    Tk.Flex {
        direction: Tk.Flex.Column
        Repeater {
            model: strip.running
            delegate: JobRow {
                required property var modelData
                job: modelData
                compact: true
            }
        }
    }
}
