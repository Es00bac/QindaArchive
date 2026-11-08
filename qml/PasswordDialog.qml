// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Asks for an archive password on behalf of a running Job.
Tk.Dialog {
    id: dialog
    objectName: "passwordDialog"
    property var job: null
    readonly property var data: job ? job.promptData : ({})
    title: "Password required"
    subtitle: data.archive || ""
    primaryText: "Unlock"
    secondaryText: "Cancel"
    primaryEnabled: field.text.length > 0
    dialogWidth: Tk.Theme.size.dialogWidth
    property bool answered: false

    onOpened: {
        answered = false
        field.text = ""
        field.forceActiveFocus()
    }
    onAccepted: {
        answered = true
        if (job) job.answerPassword(field.text, true)
        field.text = ""
    }
    onClosed: {
        if (!answered && job) job.answerPassword("", false)
        field.text = ""
    }

    Tk.Flex {
        direction: Tk.Flex.Column
        gap: Tk.Theme.space.md
        Tk.Notice {
            visible: dialog.data.retry === true
            variant: "danger"
            text: "That password did not work. Try again."
        }
        Tk.Label {
            text: "“" + (dialog.data.archive || "This archive") + "” is encrypted. Enter its password to continue."
            wrapMode: Text.Wrap
        }
        Tk.TextField {
            id: field
            objectName: "passwordField"
            echoMode: show.checked ? TextInput.Normal : TextInput.Password
            placeholderText: "Password"
            iconName: "lock"
            tooltip: "Archive password"
            onAccepted: if (text.length > 0) dialog.accept()
        }
        Tk.CheckBox { id: show; text: "Show password"; small: true }
    }
}
