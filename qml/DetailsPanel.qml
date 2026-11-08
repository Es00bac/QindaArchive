// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Right-hand details: the selected entry, or the archive itself when
// nothing (or several things) are selected.
Tk.Box {
    id: panel
    objectName: "detailsPanel"
    property var doc: null
    property var actions: null
    readonly property var entries: doc ? doc.entries : null
    readonly property int count: entries ? entries.selectionCount : 0
    property var info: ({})
    color: Tk.Theme.color.panel

    function refresh() {
        if (!doc || count !== 1) {
            info = ({})
            return
        }
        info = doc.entryInfo(doc.selectedPaths()[0])
    }
    Connections {
        target: panel.entries
        function onSelectionChanged() { panel.refresh() }
    }
    Connections {
        target: panel.doc
        function onLoaded() { panel.refresh() }
    }

    Tk.Scroll {
        anchors.fill: parent
        Tk.Flex {
            width: panel.width
            direction: Tk.Flex.Column
            padding: Tk.Theme.space.lg
            gap: Tk.Theme.space.sm

            // --- Selected entry ----------------------------------------------
            Tk.Flex {
                visible: panel.count === 1 && panel.info.name !== undefined
                direction: Tk.Flex.Column
                gap: Tk.Theme.space.xs
                Tk.Flex {
                    align: Tk.Flex.Center
                    gap: Tk.Theme.space.sm
                    Tk.Icon {
                        name: panel.info.isDir ? "folder" : "file"
                        size: Tk.Theme.size.iconXl
                        color: panel.info.isDir ? Tk.Theme.color.accent : Tk.Theme.color.textMuted
                    }
                    Tk.Heading {
                        level: 3
                        text: panel.info.name || ""
                        Tk.Flex.shrink: 1
                        Tk.Flex.minWidth: 0
                        wrapMode: Text.WrapAnywhere
                        maximumLineCount: 3
                    }
                }
                Tk.Caption { text: panel.info.path || ""; wrapMode: Text.WrapAnywhere; elide: Text.ElideNone }
                Tk.Divider { }
                Tk.KeyValue { key: "Size"; value: panel.info.size || "" }
                Tk.KeyValue { key: "Packed"; value: panel.info.packed || "—"; visible: !!panel.info.packed }
                Tk.KeyValue { key: "Ratio"; value: panel.info.ratio || ""; visible: !!panel.info.ratio }
                Tk.KeyValue { key: "Modified"; value: panel.info.modified || ""; visible: !!panel.info.modified }
                Tk.KeyValue { key: "Permissions"; value: panel.info.mode || ""; visible: !!panel.info.mode }
                Tk.KeyValue { key: "Owner"; value: panel.info.owner || ""; visible: !!panel.info.owner }
                Tk.KeyValue { key: "Method"; value: panel.info.method || ""; visible: !!panel.info.method }
                Tk.KeyValue { key: "CRC"; value: panel.info.crc || ""; visible: !!panel.info.crc }
                Tk.KeyValue { key: "Link to"; value: panel.info.link || ""; visible: !!panel.info.link }
                Tk.KeyValue { key: "Encrypted"; value: "Yes"; visible: panel.info.encrypted === true; accent: true }
                Tk.Caption { text: panel.info.comment || ""; visible: !!panel.info.comment; wrapMode: Text.Wrap }
                Tk.Flex {
                    gap: Tk.Theme.space.sm
                    wrap: Tk.Flex.Wrap
                    Tk.Button { text: "Open"; small: true; iconName: "external-link"; onClicked: panel.doc.activateRow(panel.entries.currentRow) }
                    Tk.Button { text: "Extract…"; small: true; iconName: "download"; onClicked: panel.actions.extract(true) }
                }
            }

            // --- Archive / multi-selection -----------------------------------
            Tk.Flex {
                visible: panel.count !== 1 || panel.info.name === undefined
                direction: Tk.Flex.Column
                gap: Tk.Theme.space.xs
                Tk.Flex {
                    align: Tk.Flex.Center
                    gap: Tk.Theme.space.sm
                    Tk.Icon { name: "archive"; size: Tk.Theme.size.iconXl; color: Tk.Theme.color.accent }
                    Tk.Heading {
                        level: 3
                        text: panel.doc ? panel.doc.fileName : ""
                        Tk.Flex.shrink: 1
                        Tk.Flex.minWidth: 0
                        wrapMode: Text.WrapAnywhere
                        maximumLineCount: 3
                    }
                }
                Tk.Caption {
                    text: panel.count > 1 ? panel.entries.selectionSummary : (panel.doc ? panel.doc.formatName : "")
                    wrapMode: Text.Wrap
                }
                Tk.Divider { }
                Repeater {
                    model: panel.doc ? panel.doc.properties.filter(p => ["Size on disk", "Uncompressed", "Ratio", "Files", "Folders", "Method", "Solid", "Encrypted files", "Opened with"].indexOf(p.key) >= 0) : []
                    delegate: Tk.KeyValue {
                        required property var modelData
                        key: modelData.key
                        value: modelData.value
                    }
                }
                Tk.Caption {
                    visible: panel.doc && panel.doc.comment.length > 0
                    text: panel.doc ? panel.doc.comment : ""
                    wrapMode: Text.Wrap
                }
                Tk.Flex {
                    gap: Tk.Theme.space.sm
                    wrap: Tk.Flex.Wrap
                    Tk.Button { text: "Extract All…"; small: true; variant: "accent"; iconName: "download"; onClicked: panel.actions.extract(false) }
                    Tk.Button { text: "Properties"; small: true; iconName: "info"; onClicked: panel.actions.showProperties() }
                }
            }
        }
    }
}
