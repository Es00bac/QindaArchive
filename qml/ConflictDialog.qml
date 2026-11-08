// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// "A file with this name already exists" for a running extraction Job.
Tk.Dialog {
    id: dialog
    objectName: "conflictDialog"
    property var job: null
    readonly property var data: job ? job.promptData : ({})
    property bool answered: false
    title: "File already exists"
    subtitle: data.path || ""
    primaryText: data.existingIsDir && !data.incomingIsDir ? "" : "Replace"
    secondaryText: "Skip"
    tertiaryText: "Keep Both"
    dialogWidth: Tk.Theme.size.dialogWidth * 1.25

    function answer(choice) {
        if (answered || !job)
            return
        answered = true
        job.answerConflict(applyAll.checked && choice !== "cancel" ? choice + "-all" : choice)
    }
    onOpened: { answered = false; applyAll.checked = false }
    onAccepted: answer("overwrite")
    onRejected: answer("skip")
    onTertiary: { answer("rename"); close() }
    onClosed: answer("cancel")

    Tk.Flex {
        direction: Tk.Flex.Column
        gap: Tk.Theme.space.md
        Tk.Label {
            text: "“" + (dialog.data.path || "") + "” is already in the destination folder."
            wrapMode: Text.Wrap
        }
        Tk.Grid {
            columns: "auto 1fr 1fr"
            columnGap: Tk.Theme.space.lg
            rowGap: Tk.Theme.space.xs
            Tk.Caption { text: "" }
            Tk.Overline { title: "On disk" }
            Tk.Overline { title: "From archive" }
            Tk.Caption { text: "Size" }
            Tk.Mono { text: dialog.data.existingIsDir ? "folder" : (dialog.data.existingSize || "—") }
            Tk.Mono { text: dialog.data.incomingIsDir ? "folder" : (dialog.data.incomingSize || "—") }
            Tk.Caption { text: "Modified" }
            Tk.Mono { text: dialog.data.existingModified || "—" }
            Tk.Mono {
                text: (dialog.data.incomingModified || "—") + (dialog.data.incomingNewer ? "  (newer)" : "")
                color: dialog.data.incomingNewer ? Tk.Theme.color.accent : Tk.Theme.color.text
            }
        }
        Tk.Caption {
            visible: dialog.data.existingIsDir === true && dialog.data.incomingIsDir !== true
            text: "A folder cannot be replaced by a file; choose Keep Both or Skip."
            wrapMode: Text.Wrap
        }
        Tk.Flex {
            align: Tk.Flex.Center
            gap: Tk.Theme.space.md
            Tk.CheckBox { id: applyAll; objectName: "conflictApplyAll"; text: "Do this for all remaining conflicts"; Tk.Flex.grow: 1 }
            Tk.Button { text: "Stop extracting"; small: true; variant: "ghost"; onClicked: dialog.close() }
        }
    }
}
