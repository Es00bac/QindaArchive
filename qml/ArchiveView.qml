// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// One open archive: path bar, file list, details pane, and its loading and
// error states. Dialog-backed actions are requested from Main through `actions`.
Item {
    id: view
    objectName: "archiveView"
    property var doc: null
    property var actions: null          // Main's action object
    property bool detailsVisible: true
    readonly property var entries: doc ? doc.entries : null
    readonly property alias list: entryList

    function focusList() { entryList.forceActiveFocus() }
    function focusSearch() { search.forceActiveFocus(); search.selectAll() }

    Tk.Flex {
        anchors.fill: parent
        direction: Tk.Flex.Column

        // --- Location bar ---------------------------------------------------
        Tk.Box {
            objectName: "locationBar"
            visible: view.doc && view.doc.state === "ready"
            padding: Tk.Theme.space.sm
            paddingLeft: Tk.Theme.space.md
            paddingRight: Tk.Theme.space.md
            color: Tk.Theme.color.surface
            borderBottom: Tk.Theme.size.border
            borderColor: Tk.Theme.color.divider
            Tk.Flex {
                align: Tk.Flex.Center
                gap: Tk.Theme.space.sm
                Tk.IconButton {
                    objectName: "goUp"
                    iconName: "arrow-up"
                    tooltip: "Up one folder · Backspace"
                    enabled: view.doc && view.doc.canGoUp
                    onClicked: view.doc.goUp()
                }
                PathBar {
                    objectName: "breadcrumb"
                    Tk.Flex.grow: 1
                    Tk.Flex.shrink: 1
                    Tk.Flex.minWidth: 0
                    path: view.doc ? view.doc.breadcrumb : []
                    onNavigateRequested: function(id) { view.doc.enterFolder(id) }
                }
                Tk.Badge {
                    visible: view.doc && view.doc.encrypted
                    text: "Encrypted"
                    variant: "warning"
                    tooltip: "Some contents are password protected"
                }
                Tk.Badge {
                    visible: view.doc && view.doc.readOnly
                    text: "Read-only"
                    tooltip: "The installed backends can read this archive but not modify it"
                }
                Tk.SearchField {
                    id: search
                    objectName: "archiveSearch"
                    implicitWidth: Tk.Theme.size.fieldWidth * 2
                    placeholderText: "Search in archive"
                    tooltip: "Find files anywhere in this archive · Ctrl+F"
                    onSearched: function(text) { view.doc.searchText = text }
                    Connections {
                        target: view.doc
                        function onSearchChanged() {
                            if (search.text !== view.doc.searchText)
                                search.text = view.doc.searchText
                        }
                    }
                    Keys.onDownPressed: entryList.forceActiveFocus()
                }
            }
        }

        // --- Body -------------------------------------------------------------
        Item {
            Tk.Flex.grow: 1
            implicitHeight: Tk.Theme.size.row * 4

            Tk.Flex {
                anchors.fill: parent
                visible: view.doc && view.doc.state === "ready"
                EntryList {
                    id: entryList
                    doc: view.doc
                    Tk.Flex.grow: 1
                    Tk.Flex.shrink: 1
                    Tk.Flex.minWidth: Tk.Theme.size.panelMinWidth
                    onActivated: function(row) { view.doc.activateRow(row) }
                    onContextMenuRequested: function(x, y) {
                        contextMenu.x = x
                        contextMenu.y = y
                        contextMenu.open()
                    }
                    onFilesDropped: function(urls, folder) { view.actions.addDropped(urls, folder) }
                }
                Tk.Divider { vertical: true; visible: details.visible }
                DetailsPanel {
                    id: details
                    visible: view.detailsVisible && view.width > Tk.Theme.size.panelMinWidth * 3
                    doc: view.doc
                    implicitWidth: Tk.Theme.size.panelMinWidth * 1.3
                    actions: view.actions
                }
            }

            // Loading
            Tk.Flex {
                anchors.centerIn: parent
                visible: view.doc && view.doc.state === "loading"
                direction: Tk.Flex.Column
                align: Tk.Flex.Center
                gap: Tk.Theme.space.md
                Tk.Spinner { size: Tk.Theme.size.iconXl * 2; running: parent.visible }
                Tk.Label { text: view.doc ? "Reading " + view.doc.fileName + "…" : "" }
                Tk.Button { text: "Cancel"; small: true; variant: "ghost"; onClicked: view.doc.cancelLoading() }
            }

            // Error
            Tk.Flex {
                anchors.centerIn: parent
                width: Math.min(parent.width - Tk.Theme.space.xxl * 2, Tk.Theme.size.dialogWidth * 1.5)
                visible: view.doc && view.doc.state === "error"
                direction: Tk.Flex.Column
                gap: Tk.Theme.space.md
                Tk.EmptyState {
                    iconName: "circle-alert"
                    title: "Cannot open this archive"
                    text: view.doc ? view.doc.errorText : ""
                    maxTextWidth: Tk.Theme.size.dialogWidth
                }
                Tk.Box {
                    visible: view.doc && view.doc.errorDetails.length > 0 && showDetails.checked
                    color: Tk.Theme.color.inputBg
                    radius: Tk.Theme.radius.md
                    padding: Tk.Theme.space.md
                    Tk.Mono { text: view.doc ? view.doc.errorDetails : ""; wrapMode: Text.WrapAnywhere; elide: Text.ElideNone }
                }
                Tk.Flex {
                    justify: Tk.Flex.Center
                    gap: Tk.Theme.space.sm
                    Tk.Button { text: "Try again"; iconName: "refresh-cw"; onClicked: view.doc.reload() }
                    Tk.Button {
                        id: showDetails
                        text: "Details"
                        checkable: true
                        variant: "ghost"
                        visible: view.doc && view.doc.errorDetails.length > 0
                    }
                    Tk.Button { text: "Backends…"; variant: "ghost"; onClicked: view.actions.showBackends() }
                }
            }
        }
    }

    // Dropping files anywhere on the list adds them to the current folder.
    DropArea {
        anchors.fill: parent
        enabled: view.doc && view.doc.state === "ready"
        keys: ["text/uri-list"]
        onEntered: function(drag) { drag.accepted = drag.formats.indexOf(entryList.ownDragFormat) < 0 }
        onDropped: function(drop) {
            if (drop.hasUrls && drop.formats.indexOf(entryList.ownDragFormat) < 0) {
                view.actions.addDropped(drop.urls, view.doc.currentFolder)
                drop.accept(Qt.CopyAction)
            }
        }
    }

    Tk.Menu {
        id: contextMenu
        readonly property int selected: view.entries ? view.entries.selectionCount : 0
        readonly property bool single: selected === 1
        Tk.MenuItem {
            text: "Open"
            iconName: "external-link"
            enabled: contextMenu.single
            onTriggered: view.doc.activateRow(view.entries.currentRow)
        }
        Tk.MenuItem {
            text: contextMenu.selected > 0 ? "Extract " + (contextMenu.single ? "“" + view.doc.selectedPaths()[0].split("/").pop() + "”" : contextMenu.selected + " items") + "…" : "Extract All…"
            iconName: "download"
            shortcut: "Ctrl+E"
            onTriggered: view.actions.extract(contextMenu.selected > 0)
        }
        Tk.MenuSeparator { }
        Tk.MenuItem {
            text: "Add Files Here…"
            iconName: "file-plus"
            enabled: view.doc && view.doc.canAdd
            onTriggered: view.actions.addFiles()
        }
        Tk.MenuItem {
            text: "New Folder…"
            iconName: "folder-plus"
            shortcut: "Ctrl+Shift+N"
            enabled: view.doc && view.doc.canAdd
            onTriggered: view.actions.newFolder()
        }
        Tk.MenuItem {
            text: "Rename…"
            iconName: "pencil"
            shortcut: "F2"
            enabled: contextMenu.single && view.doc.canRename
            onTriggered: view.actions.rename()
        }
        Tk.MenuItem {
            text: "Delete"
            iconName: "trash-2"
            shortcut: "Del"
            danger: true
            enabled: contextMenu.selected > 0 && view.doc.canDelete
            onTriggered: view.actions.deleteSelected()
        }
        Tk.MenuSeparator { }
        Tk.MenuItem {
            text: "Copy Path"
            iconName: "copy"
            enabled: contextMenu.single
            onTriggered: view.actions.copyText(view.doc.selectedPaths()[0])
        }
        Tk.MenuItem {
            text: "Select All"
            shortcut: "Ctrl+A"
            onTriggered: view.entries.selectAll()
        }
    }
}
