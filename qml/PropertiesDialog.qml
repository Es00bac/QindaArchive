// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Everything known about the open archive.
Tk.Dialog {
    id: dialog
    objectName: "propertiesDialog"
    property var doc: null
    title: "Properties"
    subtitle: doc ? doc.fileName : ""
    primaryText: "Close"
    secondaryText: ""
    dialogWidth: Tk.Theme.size.dialogWidth * 1.3

    Tk.Flex {
        direction: Tk.Flex.Column
        gap: Tk.Theme.space.xs
        Repeater {
            model: dialog.doc ? dialog.doc.properties.filter(p => p.key !== "Comment") : []
            delegate: Tk.Flex {
                required property var modelData
                gap: Tk.Theme.space.md
                Tk.Caption { text: modelData.key; Tk.Flex.basis: Tk.Theme.size.labelWidth * 1.3; Tk.Flex.shrink: 0 }
                Tk.Label {
                    text: modelData.value
                    Tk.Flex.grow: 1
                    Tk.Flex.shrink: 1
                    Tk.Flex.minWidth: 0
                    wrapMode: Text.WrapAnywhere
                    elide: Text.ElideNone
                    selectable: true
                }
            }
        }
        Tk.Overline { title: "Comment"; visible: dialog.doc && dialog.doc.comment.length > 0 }
        Tk.Box {
            visible: dialog.doc && dialog.doc.comment.length > 0
            color: Tk.Theme.color.inputBg
            radius: Tk.Theme.radius.md
            padding: Tk.Theme.space.md
            Tk.Mono { text: dialog.doc ? dialog.doc.comment : ""; wrapMode: Text.Wrap; elide: Text.ElideNone }
        }
    }
}
