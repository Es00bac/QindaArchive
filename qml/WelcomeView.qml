// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Shown with no archive open: open / create, recent archives, support summary.
Item {
    id: welcome
    objectName: "welcomeView"
    property var actions: null
    property bool dropActive: false
    readonly property int readable: App.supportMatrix.filter(f => f.read).length
    readonly property int writable: App.supportMatrix.filter(f => f.write).length

    Tk.Scroll {
        anchors.fill: parent
        Tk.Flex {
            width: welcome.width
            direction: Tk.Flex.Column
            align: Tk.Flex.Center
            padding: Tk.Theme.space.xxxl
            gap: Tk.Theme.space.xl

            Tk.Box {
                objectName: "dropZone"
                implicitWidth: Math.min(welcome.width - Tk.Theme.space.xxxl * 2, Tk.Theme.size.dialogWidth * 1.6)
                radius: Tk.Theme.radius.xl
                padding: Tk.Theme.space.xxl
                color: welcome.dropActive ? Tk.Theme.color.dropZone : Tk.Theme.color.panelAlt
                borderWidth: Tk.Theme.size.border
                borderColor: welcome.dropActive ? Tk.Theme.color.accent : Tk.Theme.color.border
                Tk.Flex {
                    direction: Tk.Flex.Column
                    align: Tk.Flex.Center
                    gap: Tk.Theme.space.md
                    Tk.Icon { name: "archive"; size: Tk.Theme.size.iconXl * 3; color: Tk.Theme.color.accent }
                    Tk.Heading { level: 1; text: "QindaArchive" }
                    Tk.Label {
                        text: "Drop archives here to open them — or any files and folders to compress them."
                        muted: true
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        Tk.Flex.alignSelf: Tk.Flex.Stretch
                    }
                    Tk.Flex {
                        gap: Tk.Theme.space.sm
                        Tk.Button {
                            objectName: "welcomeOpen"
                            text: "Open Archive…"
                            iconName: "folder-open"
                            variant: "accent"
                            large: true
                            onClicked: welcome.actions.openArchives()
                        }
                        Tk.Button {
                            objectName: "welcomeCreate"
                            text: "New Archive…"
                            iconName: "package"
                            large: true
                            onClicked: welcome.actions.newArchive([])
                        }
                    }
                    Tk.Caption {
                        text: welcome.readable + " formats readable · " + welcome.writable + " writable with the installed backends"
                    }
                    Tk.Button {
                        text: "Formats and backends…"
                        small: true
                        variant: "ghost"
                        onClicked: welcome.actions.showBackends()
                    }
                }
            }

            Tk.Flex {
                visible: App.recentArchives.length > 0
                implicitWidth: Math.min(welcome.width - Tk.Theme.space.xxxl * 2, Tk.Theme.size.dialogWidth * 1.6)
                direction: Tk.Flex.Column
                gap: Tk.Theme.space.xs
                Tk.Flex {
                    align: Tk.Flex.Center
                    Tk.Overline { title: "Recent archives"; Tk.Flex.grow: 1 }
                    Tk.Button { text: "Clear"; small: true; variant: "ghost"; onClicked: App.clearRecent() }
                }
                Repeater {
                    model: App.recentArchives
                    delegate: Tk.ListRow {
                        required property string modelData
                        text: App.fileName(modelData)
                        secondaryText: App.parentDir(modelData)
                        iconName: "archive"
                        tooltip: modelData
                        Tk.Flex.alignSelf: Tk.Flex.Stretch
                        onClicked: App.open(modelData)
                    }
                }
            }
        }
    }
}
