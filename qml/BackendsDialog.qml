// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Which archive programs are installed, and what that means per format.
Tk.Dialog {
    id: dialog
    objectName: "backendsDialog"
    title: "Formats and backends"
    subtitle: "What QindaArchive can open and create on this computer"
    primaryText: "Close"
    secondaryText: ""
    tertiaryText: "Refresh"
    dialogWidth: Tk.Theme.size.dialogWidth * 2
    onTertiary: App.refreshBackends()
    property string filter: ""

    Tk.Flex {
        direction: Tk.Flex.Column
        gap: Tk.Theme.space.md
        Tk.Flex {
            gap: Tk.Theme.space.md
            align: Tk.Flex.Center
            Tk.Segmented { id: tabs; objectName: "backendsTabs"; model: ["Formats", "Backends"] }
            Tk.Spacer { }
            Tk.SearchField {
                visible: tabs.currentIndex === 0
                implicitWidth: Tk.Theme.size.fieldWidth * 2
                placeholderText: "Filter formats"
                onSearched: function(text) { dialog.filter = text.toLowerCase() }
            }
        }
        Tk.Scroll {
            implicitHeight: Tk.Theme.size.row * 18
            Tk.Flex {
                width: parent ? parent.width : 0
                direction: Tk.Flex.Column
                gap: Tk.Theme.space.xs
                Repeater {
                    model: tabs.currentIndex === 0
                           ? App.supportMatrix.filter(f => dialog.filter.length === 0
                                 || (f.name + " " + f.extensions + " " + f.kind).toLowerCase().indexOf(dialog.filter) >= 0)
                           : []
                    delegate: Tk.Box {
                        required property var modelData
                        padding: Tk.Theme.space.sm
                        radius: Tk.Theme.radius.sm
                        color: Tk.Theme.color.panelAlt
                        Tk.Flex {
                            gap: Tk.Theme.space.md
                            align: Tk.Flex.Center
                            Tk.Icon {
                                name: modelData.read ? "circle-check" : "circle-alert"
                                color: modelData.read ? Tk.Theme.color.success : Tk.Theme.color.textMuted
                            }
                            Tk.Flex {
                                direction: Tk.Flex.Column
                                Tk.Flex.grow: 1
                                Tk.Flex.shrink: 1
                                Tk.Flex.minWidth: 0
                                Tk.Label { text: modelData.name + "  ·  " + modelData.kind; font.weight: Font.DemiBold }
                                Tk.Caption { text: modelData.extensions }
                                Tk.Caption {
                                    text: modelData.read ? "Opens with " + modelData.readers
                                                           + (modelData.write ? " · creates with " + modelData.writers : " · read-only")
                                                         : (modelData.hint.length > 0 ? modelData.hint : "No installed backend")
                                    color: modelData.read ? Tk.Theme.color.textMuted : Tk.Theme.color.warning
                                    wrapMode: Text.Wrap
                                }
                            }
                            Tk.Badge { visible: modelData.write; text: "Write"; variant: "accent" }
                            Tk.Badge { visible: modelData.read; text: "Read"; variant: "success" }
                        }
                    }
                }
                Repeater {
                    model: tabs.currentIndex === 1 ? App.backends : []
                    delegate: Tk.Box {
                        required property var modelData
                        padding: Tk.Theme.space.sm
                        radius: Tk.Theme.radius.sm
                        color: Tk.Theme.color.panelAlt
                        Tk.Flex {
                            gap: Tk.Theme.space.md
                            align: Tk.Flex.Center
                            Tk.Icon {
                                name: modelData.available ? "circle-check" : "circle-alert"
                                color: modelData.available ? Tk.Theme.color.success : Tk.Theme.color.warning
                            }
                            Tk.Flex {
                                direction: Tk.Flex.Column
                                Tk.Flex.grow: 1
                                Tk.Flex.shrink: 1
                                Tk.Flex.minWidth: 0
                                Tk.Label { text: modelData.name; font.weight: Font.DemiBold }
                                Tk.Caption { text: modelData.available ? modelData.version.split("\n")[0] : modelData.hint; wrapMode: Text.Wrap }
                                Tk.Caption { visible: modelData.programs.length > 0; text: modelData.programs; wrapMode: Text.WrapAnywhere }
                                Tk.Caption { visible: modelData.notes.length > 0; text: modelData.notes; wrapMode: Text.Wrap }
                            }
                            Tk.Badge { text: modelData.formats + " formats" }
                        }
                    }
                }
            }
        }
    }
}
