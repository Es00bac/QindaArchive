// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// QindaArchive main window: menus, toolbar, archive tabs, content, tasks
// and status. Actions and dialogs live in AppActions.
Tk.AppWindow {
    id: window
    objectName: "qindaarchiveWindow"
    title: (doc ? doc.fileName + " — " : "") + "QindaArchive"
    width: 1180
    height: 760
    minimumWidth: 640
    minimumHeight: 420
    readonly property var doc: App.current
    readonly property bool ready: doc !== null && doc.state === "ready"
    readonly property int selectionCount: ready ? doc.entries.selectionCount : 0
    property bool detailsVisible: true

    function focusList() { archiveView.focusList() }

    // --- Shortcuts -------------------------------------------------------------
    Shortcut { sequences: [StandardKey.Open]; onActivated: actions.openArchives() }
    Shortcut { sequences: [StandardKey.New]; onActivated: actions.newArchive([]) }
    Shortcut { sequence: "Ctrl+W"; enabled: window.doc !== null; onActivated: App.closeDocument(App.currentIndex) }
    Shortcut { sequences: [StandardKey.Quit]; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+E"; enabled: window.ready; onActivated: actions.extract(window.selectionCount > 0) }
    Shortcut { sequence: "Ctrl+Shift+E"; enabled: window.ready; onActivated: actions.extractHere() }
    Shortcut { sequence: "Ctrl+T"; enabled: window.ready && window.doc.canTest; onActivated: actions.test() }
    Shortcut { sequence: "F2"; enabled: window.ready && window.doc.canRename && window.selectionCount === 1; onActivated: actions.rename() }
    Shortcut { sequences: [StandardKey.Delete]; enabled: window.ready && window.doc.canDelete && window.selectionCount > 0; onActivated: actions.deleteSelected() }
    Shortcut { sequence: "Ctrl+Shift+N"; enabled: window.ready && window.doc.canAdd; onActivated: actions.newFolder() }
    Shortcut { sequence: "Ctrl+Shift+A"; enabled: window.ready && window.doc.canAdd; onActivated: actions.addFiles() }
    Shortcut { sequences: [StandardKey.Find]; enabled: window.ready; onActivated: archiveView.focusSearch() }
    Shortcut { sequence: "Alt+Return"; enabled: window.ready; onActivated: actions.showProperties() }
    Shortcut { sequence: "F5"; enabled: window.doc !== null; onActivated: App.reloadCurrent() }
    Shortcut { sequence: "Ctrl+B"; onActivated: window.detailsVisible = !window.detailsVisible }
    Shortcut { sequence: "Ctrl+I"; enabled: window.ready; onActivated: window.doc.entries.invertSelection() }
    Shortcut { sequence: "Ctrl+Tab"; enabled: App.documents.length > 1; onActivated: App.currentIndex = (App.currentIndex + 1) % App.documents.length }
    Shortcut { sequence: "Ctrl+Shift+Tab"; enabled: App.documents.length > 1; onActivated: App.currentIndex = (App.currentIndex + App.documents.length - 1) % App.documents.length }

    menuBar: Tk.MenuBar {
        Tk.Menu {
            title: "&File"
            Tk.MenuItem { text: "New Archive…"; iconName: "package"; shortcut: "Ctrl+N"; onTriggered: actions.newArchive([]) }
            Tk.MenuItem { text: "Open…"; iconName: "folder-open"; shortcut: "Ctrl+O"; onTriggered: actions.openArchives() }
            Tk.Menu {
                title: "Open Recent"
                enabled: App.recentArchives.length > 0
                Repeater {
                    model: App.recentArchives
                    delegate: Tk.MenuItem {
                        required property string modelData
                        text: App.fileName(modelData)
                        tooltip: modelData
                        onTriggered: App.open(modelData)
                    }
                }
                Tk.MenuSeparator { }
                Tk.MenuItem { text: "Clear Recent"; onTriggered: App.clearRecent() }
            }
            Tk.MenuItem { text: "Close Tab"; shortcut: "Ctrl+W"; enabled: window.doc !== null; onTriggered: App.closeDocument(App.currentIndex) }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "Convert To…"; iconName: "replace"; enabled: window.ready; onTriggered: actions.convert() }
            Tk.MenuItem { text: "Properties"; iconName: "info"; shortcut: "Alt+Return"; enabled: window.ready; onTriggered: actions.showProperties() }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "Quit"; shortcut: "Ctrl+Q"; onTriggered: Qt.quit() }
        }
        Tk.Menu {
            title: "&Edit"
            Tk.MenuItem { text: "Select All"; shortcut: "Ctrl+A"; enabled: window.ready; onTriggered: window.doc.entries.selectAll() }
            Tk.MenuItem { text: "Invert Selection"; shortcut: "Ctrl+I"; enabled: window.ready; onTriggered: window.doc.entries.invertSelection() }
            Tk.MenuItem { text: "Select None"; enabled: window.ready; onTriggered: window.doc.entries.clearSelection() }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "Rename…"; iconName: "pencil"; shortcut: "F2"; enabled: window.ready && window.doc.canRename && window.selectionCount === 1; onTriggered: actions.rename() }
            Tk.MenuItem { text: "Delete"; iconName: "trash-2"; shortcut: "Del"; danger: true; enabled: window.ready && window.doc.canDelete && window.selectionCount > 0; onTriggered: actions.deleteSelected() }
            Tk.MenuItem { text: "New Folder…"; iconName: "folder-plus"; shortcut: "Ctrl+Shift+N"; enabled: window.ready && window.doc.canAdd; onTriggered: actions.newFolder() }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "Find in Archive"; iconName: "search"; shortcut: "Ctrl+F"; enabled: window.ready; onTriggered: archiveView.focusSearch() }
        }
        Tk.Menu {
            title: "&Archive"
            Tk.MenuItem { text: "Extract…"; iconName: "download"; shortcut: "Ctrl+E"; enabled: window.ready; onTriggered: actions.extract(window.selectionCount > 0) }
            Tk.MenuItem { text: "Extract Here"; iconName: "file-down"; shortcut: "Ctrl+Shift+E"; enabled: window.ready; onTriggered: actions.extractHere() }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "Add Files…"; iconName: "file-plus"; shortcut: "Ctrl+Shift+A"; enabled: window.ready && window.doc.canAdd; onTriggered: actions.addFiles() }
            Tk.MenuItem { text: "Add Folder…"; iconName: "folder-plus"; enabled: window.ready && window.doc.canAdd; onTriggered: actions.addFolder() }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "Test Integrity"; iconName: "circle-check"; shortcut: "Ctrl+T"; enabled: window.ready && window.doc.canTest; onTriggered: actions.test() }
            Tk.MenuItem { text: "Reload"; iconName: "refresh-cw"; shortcut: "F5"; enabled: window.doc !== null; onTriggered: App.reloadCurrent() }
        }
        Tk.Menu {
            title: "&View"
            Tk.MenuItem { text: "Up One Folder"; iconName: "arrow-up"; shortcut: "Backspace"; enabled: window.ready && window.doc.canGoUp; onTriggered: window.doc.goUp() }
            Tk.MenuItem { text: "Details Panel"; checkable: true; checked: window.detailsVisible; shortcut: "Ctrl+B"; onTriggered: window.detailsVisible = !window.detailsVisible }
            Tk.MenuItem { text: "Toolbar"; checkable: true; checked: window.toolBarsVisible; onTriggered: window.toolBarsVisible = !window.toolBarsVisible }
            Tk.MenuItem { text: "Status Bar"; checkable: true; checked: window.statusBarVisible; onTriggered: window.statusBarVisible = !window.statusBarVisible }
        }
        Tk.Menu {
            title: "&Tools"
            Tk.MenuItem { text: "Formats and Backends…"; iconName: "wrench"; onTriggered: actions.showBackends() }
            Tk.MenuSeparator { }
            Tk.Menu {
                title: "When Extracting Over Files"
                Repeater {
                    model: [{ t: "Ask Me", v: "ask" }, { t: "Replace", v: "overwrite" }, { t: "Replace if Newer", v: "newer" },
                            { t: "Keep Both", v: "rename" }, { t: "Skip", v: "skip" }]
                    delegate: Tk.MenuItem {
                        required property var modelData
                        text: modelData.t
                        checkable: true
                        radio: true
                        checked: App.overwritePolicy === modelData.v
                        onTriggered: App.overwritePolicy = modelData.v
                    }
                }
            }
            Tk.MenuItem { text: "Open Folder After Extracting"; checkable: true; checked: App.openAfterExtract; onTriggered: App.openAfterExtract = !App.openAfterExtract }
        }
        Tk.Menu {
            title: "&Help"
            Tk.MenuItem { text: "Supported Formats…"; onTriggered: actions.showBackends() }
            Tk.MenuItem { text: "About QindaArchive"; iconName: "info"; onTriggered: actions.showAbout() }
        }
    }

    toolBars: Tk.ToolBar {
        objectName: "mainToolBar"
        width: parent ? parent.width : 0
        Tk.Button { objectName: "toolOpen"; text: "Open"; iconName: "folder-open"; variant: "ghost"; tooltip: "Open archives · Ctrl+O"; onClicked: actions.openArchives() }
        Tk.Button { objectName: "toolNew"; text: "New"; iconName: "package"; variant: "ghost"; tooltip: "Create an archive · Ctrl+N"; onClicked: actions.newArchive([]) }
        Tk.ToolSeparator { }
        Tk.Button {
            objectName: "toolExtract"
            text: window.selectionCount > 0 ? "Extract Selected" : "Extract"
            iconName: "download"
            variant: "accent"
            enabled: window.ready
            tooltip: "Extract files · Ctrl+E"
            onClicked: actions.extract(window.selectionCount > 0)
        }
        Tk.IconButton {
            iconName: "chevron-down"
            enabled: window.ready
            tooltip: "More ways to extract"
            onClicked: extractMenu.popup()
            Tk.Menu {
                id: extractMenu
                Tk.MenuItem { text: "Extract All…"; onTriggered: actions.extract(false) }
                Tk.MenuItem { text: "Extract Here"; shortcut: "Ctrl+Shift+E"; onTriggered: actions.extractHere() }
                Tk.MenuItem { text: "Extract Selected…"; enabled: window.selectionCount > 0; onTriggered: actions.extract(true) }
            }
        }
        Tk.ToolSeparator { }
        Tk.Button { objectName: "toolAdd"; text: "Add"; iconName: "file-plus"; variant: "ghost"; enabled: window.ready && window.doc.canAdd; tooltip: "Add files to this folder of the archive · Ctrl+Shift+A"; onClicked: actions.addFiles() }
        Tk.IconButton { iconName: "folder-plus"; enabled: window.ready && window.doc.canAdd; tooltip: "New folder · Ctrl+Shift+N"; onClicked: actions.newFolder() }
        Tk.IconButton { iconName: "pencil"; enabled: window.ready && window.doc.canRename && window.selectionCount === 1; tooltip: "Rename · F2"; onClicked: actions.rename() }
        Tk.IconButton { iconName: "trash-2"; danger: true; enabled: window.ready && window.doc.canDelete && window.selectionCount > 0; tooltip: "Delete from archive · Del"; onClicked: actions.deleteSelected() }
        Tk.ToolSeparator { }
        Tk.IconButton { iconName: "circle-check"; enabled: window.ready && window.doc.canTest; tooltip: "Test integrity · Ctrl+T"; onClicked: actions.test() }
        Tk.IconButton { iconName: "info"; enabled: window.ready; tooltip: "Archive properties · Alt+Return"; onClicked: actions.showProperties() }
        Tk.Spacer { }
        Tk.IconButton { iconName: "layers"; tooltip: "Formats and backends"; onClicked: actions.showBackends() }
        Tk.IconButton { iconName: "panel-right"; checkable: true; checked: window.detailsVisible; tooltip: "Details panel · Ctrl+B"; onClicked: window.detailsVisible = !window.detailsVisible }
    }

    findBar: TaskStrip { width: parent ? parent.width : 0 }

    statusBar: Tk.StatusBar {
        objectName: "statusBar"
        width: parent ? parent.width : 0
        Tk.Caption {
            text: !window.doc ? "Ready" : window.doc.state === "ready" ? window.doc.summary
                  : window.doc.state === "loading" ? "Reading " + window.doc.fileName + "…" : window.doc.errorText
            Tk.Flex.shrink: 1
            Tk.Flex.minWidth: 0
        }
        Tk.Spacer { }
        Tk.Caption { visible: window.selectionCount > 0; text: window.ready ? window.doc.entries.selectionSummary : "" }
        Tk.Divider { vertical: true; visible: window.ready; implicitHeight: Tk.Theme.size.iconSm }
        Tk.Caption { visible: window.ready; text: window.ready ? window.doc.formatName + " · " + window.doc.engineName : "" }
        Tk.Button {
            id: tasksButton
            objectName: "tasksButton"
            visible: App.jobs.filter(j => j.kind !== "open").length > 0
            small: true
            variant: "ghost"
            iconName: App.activeJobs > 0 ? "loader-circle" : "history"
            text: App.activeJobs > 0 ? App.activeJobs + " running" : "Tasks"
            tooltip: "Background tasks"
            onClicked: tasksPopover.open()
            Tk.Popover {
                id: tasksPopover
                anchorItem: tasksButton
                placement: "top"
                Tk.Flex {
                    direction: Tk.Flex.Column
                    implicitWidth: Tk.Theme.size.dialogWidth
                    Tk.Flex {
                        align: Tk.Flex.Center
                        Tk.Overline { title: "Tasks"; Tk.Flex.grow: 1 }
                        Tk.Button { text: "Clear finished"; small: true; variant: "ghost"; onClicked: App.clearFinishedJobs() }
                    }
                    Repeater {
                        model: App.jobs.filter(j => j.kind !== "open").reverse()
                        delegate: JobRow {
                            required property var modelData
                            job: modelData
                        }
                    }
                }
            }
        }
    }

    AppActions {
        id: actions
        anchors.fill: parent
        hostWindow: window
        z: 10
    }

    Tk.Flex {
        anchors.fill: parent
        direction: Tk.Flex.Column

        Tk.Box {
            objectName: "tabBar"
            visible: App.documents.length > 0
            color: Tk.Theme.color.surface
            borderBottom: Tk.Theme.size.border
            borderColor: Tk.Theme.color.divider
            paddingLeft: Tk.Theme.space.sm
            Tk.Flex {
                align: Tk.Flex.Center
                Tk.TabStrip {
                    objectName: "archiveTabs"
                    Tk.Flex.grow: 1
                    Tk.Flex.shrink: 1
                    Tk.Flex.minWidth: 0
                    closable: true
                    model: App.documents.map(d => ({ text: d.fileName, iconName: d.state === "error" ? "circle-alert" : "archive",
                                                     closable: true, tooltip: d.path }))
                    currentIndex: App.currentIndex
                    onTabActivated: function(index) { App.currentIndex = index }
                    onTabClosed: function(index) { App.closeDocument(index) }
                }
                Tk.IconButton { iconName: "plus"; tooltip: "Open another archive · Ctrl+O"; onClicked: actions.openArchives() }
            }
        }

        Item {
            Tk.Flex.grow: 1
            WelcomeView {
                id: welcome
                anchors.fill: parent
                visible: window.doc === null
                actions: actions
                dropActive: windowDrop.containsDrag
            }
            ArchiveView {
                id: archiveView
                anchors.fill: parent
                visible: window.doc !== null
                doc: window.doc
                actions: actions
                detailsVisible: window.detailsVisible
            }
            DropArea {
                id: windowDrop
                anchors.fill: parent
                enabled: window.doc === null
                keys: ["text/uri-list"]
                onDropped: function(drop) {
                    if (drop.hasUrls) {
                        actions.droppedOnWindow(drop.urls)
                        drop.accept(Qt.CopyAction)
                    }
                }
            }
        }
    }

    Connections {
        target: App
        function onCurrentChanged() { Qt.callLater(window.focusList) }
    }
}
