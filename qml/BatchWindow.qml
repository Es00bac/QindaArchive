// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Compact window for command-line / file-manager actions (--extract-here,
// --extract-to, --extract, --compress, --compress-as, --add-to): progress,
// prompts and the one dialog the action needs. Exits when the work is done.
Tk.AppWindow {
    id: window
    objectName: "batchWindow"
    title: "QindaArchive"
    width: 560
    height: 260
    minimumWidth: 420
    minimumHeight: 200
    readonly property var visibleJobs: App.jobs.filter(j => j.kind !== "open")
    readonly property bool dialogMode: App.batchMode === "compress" || App.batchMode === "extract"

    AppActions {
        id: actions
        anchors.fill: parent
        hostWindow: window
        z: 10
    }

    // A cancelled dialog in dialog modes ends the run.
    Timer {
        id: idleQuit
        interval: 400
        onTriggered: {
            if (window.dialogMode && App.jobs.length === 0 && !window.anyDialogOpen())
                Qt.quit()
        }
    }
    function anyDialogOpen() {
        for (const c of actions.children)
            if (c.opened === true)
                return true
        return false
    }
    Timer {
        interval: 600
        running: window.dialogMode
        repeat: true
        onTriggered: idleQuit.restart()
    }

    Tk.Flex {
        anchors.fill: parent
        direction: Tk.Flex.Column
        padding: Tk.Theme.space.lg
        gap: Tk.Theme.space.md
        Tk.Flex {
            align: Tk.Flex.Center
            gap: Tk.Theme.space.md
            Tk.Icon { name: "archive"; size: Tk.Theme.size.iconXl; color: Tk.Theme.color.accent }
            Tk.Flex {
                direction: Tk.Flex.Column
                Tk.Flex.grow: 1
                Tk.Flex.shrink: 1
                Tk.Flex.minWidth: 0
                Tk.Heading {
                    level: 3
                    text: App.batchMode.startsWith("extract") ? "Extracting"
                        : App.batchMode === "add-to" ? "Adding to archive" : "Compressing"
                }
                Tk.Caption {
                    text: App.batchPaths.map(p => App.fileName(p)).join(", ")
                    elide: Text.ElideMiddle
                }
            }
        }
        Tk.Scroll {
            Tk.Flex.grow: 1
            Tk.Flex {
                width: parent ? parent.width : 0
                direction: Tk.Flex.Column
                gap: Tk.Theme.space.xs
                Repeater {
                    model: window.visibleJobs
                    delegate: JobRow {
                        required property var modelData
                        job: modelData
                        compact: true
                        color: Tk.Theme.color.panelAlt
                        radius: Tk.Theme.radius.md
                    }
                }
                Tk.Caption {
                    visible: window.visibleJobs.length === 0
                    text: window.dialogMode ? "Waiting for your choice…" : "Starting…"
                }
            }
        }
        Tk.Flex {
            justify: Tk.Flex.End
            gap: Tk.Theme.space.sm
            Tk.Button {
                text: "Cancel"
                visible: App.activeJobs > 0
                onClicked: { for (const j of App.jobs) if (j.running) j.cancel() }
            }
            Tk.Button {
                text: "Close"
                visible: App.activeJobs === 0
                variant: "accent"
                onClicked: Qt.quit()
            }
        }
    }
}
