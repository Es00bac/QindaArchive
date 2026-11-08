// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QtQuick.Templates as T
import QindaTK as Tk
// The archive's file list: sortable columns, multi-selection (click,
// Ctrl/Shift-click, keyboard, type-ahead), drop targets on folder rows.
// AGENT-NOTE: Tk.DataTable is single-selection only, so this list is a
// ListView over EntryModel with QindaTK theme roles; selection and sorting
// live in C++ (EntryModel) keyed by entry path.
Item {
    id: list
    objectName: "entryList"
    property var doc: null
    readonly property var entries: doc ? doc.entries : null
    readonly property bool searching: entries ? entries.searching : false
    signal contextMenuRequested(real x, real y)
    signal filesDropped(var urls, string folder)
    signal activated(int row)
    focus: true
    activeFocusOnTab: true
    Accessible.role: Accessible.Table
    Accessible.name: "Archive contents"

    readonly property var columns: [
        { key: "name", title: "Name", width: 0, show: true },
        { key: "location", title: "Folder", width: Tk.Theme.size.tableColumn * 2, show: list.searching },
        { key: "size", role: "sizeText", title: "Size", width: Tk.Theme.size.tableColumn, align: Text.AlignRight, show: true },
        { key: "packed", role: "packedText", title: "Packed", width: Tk.Theme.size.tableColumn, align: Text.AlignRight, show: list.width > Tk.Theme.size.tableColumn * 7 },
        { key: "ratio", role: "ratioText", title: "Ratio", width: Tk.Theme.size.tableColumn * 0.6, align: Text.AlignRight, show: list.width > Tk.Theme.size.tableColumn * 8 },
        { key: "modified", role: "modifiedText", title: "Modified", width: Tk.Theme.size.tableColumn * 1.6, show: list.width > Tk.Theme.size.tableColumn * 6 },
        { key: "type", role: "typeText", title: "Type", width: Tk.Theme.size.tableColumn * 1.7, show: list.width > Tk.Theme.size.tableColumn * 9 }
    ]
    readonly property var visibleColumns: columns.filter(c => c.show)

    // --- Dragging files out to the desktop or a file manager -----------------
    readonly property string ownDragFormat: "application/x-qindaarchive-drag"
    Item {
        id: dragProxy
        objectName: "dragProxy"
        visible: false
        Drag.dragType: Drag.Automatic
        Drag.supportedActions: Qt.CopyAction
        Drag.proposedAction: Qt.CopyAction
        Drag.onDragFinished: function(action) { dragProxy.Drag.active = false }
    }
    function startExternalDrag() {
        if (!doc || !entries || entries.selectionCount === 0)
            return
        const urls = doc.dragUrls(entries.selectedPaths())
        if (urls.length === 0)
            return
        const data = {}
        data["text/uri-list"] = urls.join("\r\n")
        data[ownDragFormat] = "1"
        dragProxy.Drag.mimeData = data
        dragProxy.Drag.active = true
    }

    function revealCurrent() {
        if (entries && entries.currentRow >= 0)
            view.positionViewAtIndex(entries.currentRow, ListView.Contain)
    }
    function pageRows() { return Math.max(1, Math.floor(view.height / Tk.Theme.size.row) - 1) }

    // Type-ahead: jump to the next name starting with what was typed.
    property string typed: ""
    Timer { id: typedReset; interval: 900; onTriggered: list.typed = "" }
    function typeAhead(text) {
        if (!entries || entries.count === 0)
            return
        typed += text.toLowerCase()
        typedReset.restart()
        const start = Math.max(0, entries.currentRow)
        for (let i = 0; i < entries.count; ++i) {
            const row = (start + i + (typed.length === 1 ? 1 : 0)) % entries.count
            const name = entries.pathAt(row).split("/").pop().toLowerCase()
            if (name.startsWith(typed)) {
                entries.selectRow(row, 0)
                revealCurrent()
                return
            }
        }
    }

    Keys.onPressed: function(event) {
        if (!entries)
            return
        const shift = (event.modifiers & Qt.ShiftModifier) !== 0
        const ctrl = (event.modifiers & Qt.ControlModifier) !== 0
        let handled = true
        switch (event.key) {
        case Qt.Key_Up:
            if (event.modifiers & Qt.AltModifier) doc.goUp()
            else entries.moveCurrent(-1, shift)
            break
        case Qt.Key_Down: entries.moveCurrent(1, shift); break
        case Qt.Key_PageUp: entries.moveCurrent(-pageRows(), shift); break
        case Qt.Key_PageDown: entries.moveCurrent(pageRows(), shift); break
        case Qt.Key_Home: entries.moveCurrent(-entries.count, shift); break
        case Qt.Key_End: entries.moveCurrent(entries.count, shift); break
        case Qt.Key_Return:
        case Qt.Key_Enter: if (entries.currentRow >= 0) list.activated(entries.currentRow); break
        case Qt.Key_Backspace: doc.goUp(); break
        case Qt.Key_Space:
            if (entries.currentRow >= 0) entries.selectRow(entries.currentRow, Qt.ControlModifier)
            break
        case Qt.Key_Menu: list.contextMenuRequested(list.width / 3, Tk.Theme.size.header + Tk.Theme.size.row * Math.max(0, entries.currentRow - Math.floor(view.contentY / Tk.Theme.size.row) + 1)); break
        case Qt.Key_A:
            if (ctrl) entries.selectAll()
            else handled = false
            break
        default:
            handled = false
        }
        if (!handled && !ctrl && event.text.length === 1 && event.text >= " ") {
            typeAhead(event.text)
            handled = true
        }
        if (handled) {
            revealCurrent()
            event.accepted = true
        }
    }

    Tk.Flex {
        anchors.fill: parent
        direction: Tk.Flex.Column

        // --- Header ---------------------------------------------------------
        Tk.Box {
            objectName: "entryHeader"
            implicitHeight: Tk.Theme.size.header
            color: Tk.Theme.color.headerBg
            borderBottom: Tk.Theme.size.border
            borderColor: Tk.Theme.color.divider
            Tk.Flex {
                anchors.fill: parent
                anchors.leftMargin: Tk.Theme.space.md
                anchors.rightMargin: Tk.Theme.space.md + Tk.Theme.size.scrollbar
                gap: Tk.Theme.space.md
                Repeater {
                    model: list.visibleColumns
                    delegate: Item {
                        id: headerCell
                        required property var modelData
                        objectName: "headerCell_" + modelData.key
                        implicitWidth: modelData.width
                        implicitHeight: Tk.Theme.size.header
                        Tk.Flex.grow: modelData.width === 0 ? 1 : 0
                        Tk.Flex.shrink: modelData.width === 0 ? 1 : 0
                        readonly property bool sorted: list.entries && list.entries.sortKey === modelData.key
                        Tk.Flex {
                            anchors.fill: parent
                            align: Tk.Flex.Center
                            justify: headerCell.modelData.align === Text.AlignRight ? Tk.Flex.End : Tk.Flex.Start
                            gap: Tk.Theme.space.xs
                            Tk.Caption {
                                text: headerCell.modelData.title
                                color: headerCell.sorted ? Tk.Theme.color.text : Tk.Theme.color.headerText
                                font.weight: headerCell.sorted ? Font.DemiBold : Font.Normal
                            }
                            Tk.Icon {
                                visible: headerCell.sorted
                                name: list.entries && list.entries.sortAscending ? "chevron-up" : "chevron-down"
                                size: Tk.Theme.size.iconSm
                                color: Tk.Theme.color.accent
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            enabled: headerCell.modelData.key !== "location"
                            cursorShape: Qt.PointingHandCursor
                            onClicked: list.entries.sortBy(headerCell.modelData.key)
                        }
                    }
                }
            }
        }

        // --- Rows -----------------------------------------------------------
        ListView {
            id: view
            objectName: "entryRows"
            Tk.Flex.grow: 1
            clip: true
            model: list.entries
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            currentIndex: list.entries ? list.entries.currentRow : -1
            highlightFollowsCurrentItem: false
            T.ScrollBar.vertical: Tk.ScrollBar { }

            delegate: Rectangle {
                id: row
                required property int index
                required property string name
                required property string path
                required property bool isDir
                required property string iconName
                required property string sizeText
                required property string packedText
                required property string ratioText
                required property string modifiedText
                required property string typeText
                required property string location
                required property bool selected
                required property bool encrypted
                required property bool isLink
                required property string linkTarget
                objectName: "entryRow_" + path
                width: ListView.view.width
                height: Tk.Theme.size.row
                readonly property bool current: list.entries && list.entries.currentRow === index
                color: selected ? Tk.Theme.color.selection
                     : rowMouse.containsMouse || folderDrop.containsDrag ? Tk.Theme.color.hover
                     : "transparent"
                Accessible.role: Accessible.Row
                Accessible.name: name + (isDir ? ", folder" : ", " + sizeText)
                Accessible.selectable: true
                Accessible.selected: selected

                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: Tk.Theme.size.focusRing / 2
                    border.color: Tk.Theme.color.focus
                    visible: row.current && list.activeFocus
                }
                Rectangle {
                    anchors.fill: parent
                    color: "transparent"
                    border.width: Tk.Theme.size.focusRing
                    border.color: Tk.Theme.color.accent
                    visible: folderDrop.containsDrag
                }

                Tk.Flex {
                    anchors.fill: parent
                    anchors.leftMargin: Tk.Theme.space.md
                    anchors.rightMargin: Tk.Theme.space.md + Tk.Theme.size.scrollbar
                    gap: Tk.Theme.space.md
                    align: Tk.Flex.Center
                    Repeater {
                        model: list.visibleColumns
                        delegate: Item {
                            id: cell
                            required property var modelData
                            implicitWidth: modelData.width
                            implicitHeight: Tk.Theme.size.row
                            Tk.Flex.grow: modelData.width === 0 ? 1 : 0
                            Tk.Flex.shrink: modelData.width === 0 ? 1 : 0
                            // Name column: icon, name, lock/link marks.
                            Tk.Flex {
                                visible: cell.modelData.key === "name"
                                anchors.fill: parent
                                align: Tk.Flex.Center
                                gap: Tk.Theme.space.sm
                                Tk.Icon {
                                    name: row.iconName
                                    size: Tk.Theme.size.icon
                                    color: row.isDir ? Tk.Theme.color.accent : Tk.Theme.color.textMuted
                                }
                                Tk.Label {
                                    text: row.name
                                    Tk.Flex.shrink: 1
                                    Tk.Flex.minWidth: 0
                                    color: row.selected ? Tk.Theme.color.text : Tk.Theme.color.text
                                }
                                Tk.Icon {
                                    visible: row.encrypted
                                    name: "lock"
                                    size: Tk.Theme.size.iconSm
                                    color: Tk.Theme.color.warning
                                }
                                Tk.Caption {
                                    visible: row.isLink && row.linkTarget.length > 0
                                    text: "→ " + row.linkTarget
                                    Tk.Flex.shrink: 1
                                    Tk.Flex.minWidth: 0
                                }
                            }
                            Tk.Label {
                                visible: cell.modelData.key !== "name"
                                anchors.fill: parent
                                verticalAlignment: Text.AlignVCenter
                                horizontalAlignment: cell.modelData.align === Text.AlignRight ? Text.AlignRight : Text.AlignLeft
                                text: visible ? (row[cell.modelData.role || cell.modelData.key] || "") : ""
                                muted: true
                                font.pixelSize: Tk.Theme.font.small
                                font.family: cell.modelData.align === Text.AlignRight ? Tk.Theme.font.monoFamily : Tk.Theme.font.family
                            }
                        }
                    }
                }

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    drag.target: dragProxy
                    drag.threshold: Tk.Theme.space.md
                    drag.onActiveChanged: if (drag.active) list.startExternalDrag()
                    onPressed: function(mouse) {
                        list.forceActiveFocus()
                        // Pressing an unselected row selects it so it can be dragged out.
                        if (mouse.button === Qt.LeftButton && !row.selected
                                && !(mouse.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)))
                            list.entries.selectRow(row.index, 0)
                        if (mouse.button === Qt.RightButton) {
                            list.entries.ensureSelected(row.index)
                            const p = row.mapToItem(list, mouse.x, mouse.y)
                            list.contextMenuRequested(p.x, p.y)
                        }
                    }
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.LeftButton)
                            list.entries.selectRow(row.index, mouse.modifiers)
                    }
                    onDoubleClicked: function(mouse) {
                        if (mouse.button === Qt.LeftButton)
                            list.activated(row.index)
                    }
                }
                DropArea {
                    id: folderDrop
                    anchors.fill: parent
                    enabled: row.isDir && list.doc && list.doc.canAdd
                    onEntered: function(drag) { drag.accepted = drag.hasUrls && drag.formats.indexOf(list.ownDragFormat) < 0 }
                    onDropped: function(drop) {
                        if (drop.hasUrls && drop.formats.indexOf(list.ownDragFormat) < 0) {
                            list.filesDropped(drop.urls, row.path)
                            drop.accept(Qt.CopyAction)
                        }
                    }
                }
            }

            // Clicking empty space clears the selection.
            MouseArea {
                z: -1
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: function(mouse) {
                    list.forceActiveFocus()
                    if (mouse.button === Qt.LeftButton)
                        list.entries.clearSelection()
                    else
                        list.contextMenuRequested(mouse.x, mouse.y + Tk.Theme.size.header)
                }
            }

            Tk.EmptyState {
                anchors.centerIn: parent
                visible: list.entries !== null && list.entries.count === 0
                iconName: list.searching ? "search" : "folder-open"
                title: list.searching ? "No matches" : "Empty folder"
                text: list.searching ? "Nothing in this archive matches “" + (list.doc ? list.doc.searchText : "") + "”."
                                     : (list.doc && list.doc.canAdd ? "Drop files here to add them." : "")
            }
        }
    }
}
