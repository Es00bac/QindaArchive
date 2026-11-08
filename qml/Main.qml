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

    // --- Menus and shortcuts ----------------------------------------------------
    // AGENT-NOTE: this is a plain Tk.MenuBar. QindaTK (D-361) publishes every
    // Tk.MenuBar to the QindaQt global menu and collapses it in the window
    // while the panel shows it; nothing here manages that. Menu items,
    // shortcuts and toolbar buttons all go through dispatch(id).
    function dispatch(id) {
        switch (id) {
        case "file.new": actions.newArchive([]); break
        case "file.open": actions.openArchives(); break
        case "file.close": App.closeDocument(App.currentIndex); break
        case "file.convert": actions.convert(); break
        case "file.properties": actions.showProperties(); break
        case "file.quit": Qt.quit(); break
        case "edit.select-all": window.doc.entries.selectAll(); break
        case "edit.invert": window.doc.entries.invertSelection(); break
        case "edit.select-none": window.doc.entries.clearSelection(); break
        case "edit.rename": actions.rename(); break
        case "edit.delete": actions.deleteSelected(); break
        case "edit.new-folder": actions.newFolder(); break
        case "edit.find": archiveView.focusSearch(); break
        case "archive.extract": actions.extract(window.selectionCount > 0); break
        case "archive.extract-here": actions.extractHere(); break
        case "archive.add-files": actions.addFiles(); break
        case "archive.add-folder": actions.addFolder(); break
        case "archive.test": actions.test(); break
        case "archive.reload": App.reloadCurrent(); break
        case "view.up": window.doc.goUp(); break
        case "view.next-tab": App.currentIndex = (App.currentIndex + 1) % App.documents.length; break
        case "view.prev-tab": App.currentIndex = (App.currentIndex + App.documents.length - 1) % App.documents.length; break
        case "view.details": window.detailsVisible = !window.detailsVisible; break
        case "view.toolbar": window.toolBarsVisible = !window.toolBarsVisible; break
        case "view.statusbar": window.statusBarVisible = !window.statusBarVisible; break
        case "tools.backends": actions.showBackends(); break
        case "tools.open-after": App.openAfterExtract = !App.openAfterExtract; break
        case "help.formats": actions.showBackends(); break
        case "help.about": actions.showAbout(); break
        }
    }
    readonly property bool canRename: ready && doc.canRename && selectionCount === 1
    readonly property var menuEnabled: ({
        "file.close": doc !== null, "file.convert": ready, "file.properties": ready,
        "edit.select-all": ready, "edit.invert": ready, "edit.select-none": ready && selectionCount > 0,
        "edit.rename": canRename, "edit.delete": ready && doc.canDelete && selectionCount > 0,
        "edit.new-folder": ready && doc.canAdd, "edit.find": ready,
        "archive.extract": ready, "archive.extract-here": ready,
        "archive.add-files": ready && doc.canAdd, "archive.add-folder": ready && doc.canAdd,
        "archive.test": ready && doc.canTest, "archive.reload": doc !== null,
        "view.up": ready && doc.canGoUp,
        "view.next-tab": App.documents.length > 1, "view.prev-tab": App.documents.length > 1
    })
    readonly property var shortcutTable: [
        { keys: [StandardKey.New], id: "file.new" }, { keys: [StandardKey.Open], id: "file.open" },
        { keys: ["Ctrl+W"], id: "file.close" }, { keys: ["Ctrl+Shift+C"], id: "file.convert" },
        { keys: ["Alt+Return"], id: "file.properties" }, { keys: [StandardKey.Quit], id: "file.quit" },
        { keys: ["Ctrl+I"], id: "edit.invert" }, { keys: ["Ctrl+D"], id: "edit.select-none" },
        { keys: ["F2"], id: "edit.rename" }, { keys: [StandardKey.Delete], id: "edit.delete" },
        { keys: ["Ctrl+Shift+N"], id: "edit.new-folder" }, { keys: [StandardKey.Find], id: "edit.find" },
        { keys: ["Ctrl+E"], id: "archive.extract" }, { keys: ["Ctrl+Shift+E"], id: "archive.extract-here" },
        { keys: ["Ctrl+Shift+A"], id: "archive.add-files" }, { keys: ["Ctrl+Shift+F"], id: "archive.add-folder" },
        { keys: ["Ctrl+T"], id: "archive.test" }, { keys: ["F5"], id: "archive.reload" },
        { keys: ["Alt+Up"], id: "view.up" }, { keys: ["Ctrl+Tab"], id: "view.next-tab" },
        { keys: ["Ctrl+Shift+Tab"], id: "view.prev-tab" }, { keys: ["Ctrl+B"], id: "view.details" },
        { keys: ["F1"], id: "help.formats" }
    ]
    Instantiator {
        model: window.shortcutTable
        delegate: Shortcut {
            required property var modelData
            sequences: modelData.keys
            enabled: window.menuEnabled[modelData.id] !== false
            onActivated: window.dispatch(modelData.id)
        }
    }

    menuBar: Tk.MenuBar {
        objectName: "mainMenuBar"
        Tk.Menu {
            title: "&File"
            Tk.MenuItem { objectName: "menu_file.new"; text: "&New Archive…"; shortcut: "Ctrl+N"; onTriggered: window.dispatch("file.new") }
            Tk.MenuItem { objectName: "menu_file.open"; text: "&Open…"; shortcut: "Ctrl+O"; onTriggered: window.dispatch("file.open") }
            Tk.Menu {
                id: recentMenu
                title: "Open &Recent"
                enabled: App.recentArchives.length > 0
                Instantiator {
                    model: App.recentArchives
                    delegate: Tk.MenuItem {
                        required property string modelData
                        text: App.fileName(modelData)
                        tooltip: modelData
                        onTriggered: App.open(modelData)
                    }
                    onObjectAdded: function(index, object) { recentMenu.insertItem(index, object) }
                    onObjectRemoved: function(index, object) { recentMenu.removeItem(object) }
                }
                Tk.MenuSeparator { }
                Tk.MenuItem { text: "&Clear Recent"; onTriggered: App.clearRecent() }
            }
            Tk.MenuItem { text: "&Close Tab"; shortcut: "Ctrl+W"; enabled: window.menuEnabled["file.close"]; onTriggered: window.dispatch("file.close") }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "Con&vert To…"; shortcut: "Ctrl+Shift+C"; enabled: window.menuEnabled["file.convert"]; onTriggered: window.dispatch("file.convert") }
            Tk.MenuItem { text: "&Properties"; shortcut: "Alt+Return"; enabled: window.menuEnabled["file.properties"]; onTriggered: window.dispatch("file.properties") }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "&Quit"; shortcut: "Ctrl+Q"; onTriggered: window.dispatch("file.quit") }
        }
        Tk.Menu {
            title: "&Edit"
            Tk.MenuItem { objectName: "menu_edit.select-all"; text: "Select &All"; shortcut: "Ctrl+A"; enabled: window.menuEnabled["edit.select-all"]; onTriggered: window.dispatch("edit.select-all") }
            Tk.MenuItem { text: "&Invert Selection"; shortcut: "Ctrl+I"; enabled: window.menuEnabled["edit.invert"]; onTriggered: window.dispatch("edit.invert") }
            Tk.MenuItem { text: "Select &None"; shortcut: "Ctrl+D"; enabled: window.menuEnabled["edit.select-none"]; onTriggered: window.dispatch("edit.select-none") }
            Tk.MenuSeparator { }
            Tk.MenuItem { objectName: "menu_edit.rename"; text: "&Rename…"; shortcut: "F2"; enabled: window.menuEnabled["edit.rename"]; onTriggered: window.dispatch("edit.rename") }
            Tk.MenuItem { text: "&Delete"; shortcut: "Del"; danger: true; enabled: window.menuEnabled["edit.delete"]; onTriggered: window.dispatch("edit.delete") }
            Tk.MenuItem { text: "New &Folder…"; shortcut: "Ctrl+Shift+N"; enabled: window.menuEnabled["edit.new-folder"]; onTriggered: window.dispatch("edit.new-folder") }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "&Find in Archive"; shortcut: "Ctrl+F"; enabled: window.menuEnabled["edit.find"]; onTriggered: window.dispatch("edit.find") }
        }
        Tk.Menu {
            title: "&Archive"
            Tk.MenuItem { text: "&Extract…"; shortcut: "Ctrl+E"; enabled: window.menuEnabled["archive.extract"]; onTriggered: window.dispatch("archive.extract") }
            Tk.MenuItem { text: "Extract &Here"; shortcut: "Ctrl+Shift+E"; enabled: window.menuEnabled["archive.extract-here"]; onTriggered: window.dispatch("archive.extract-here") }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "&Add Files…"; shortcut: "Ctrl+Shift+A"; enabled: window.menuEnabled["archive.add-files"]; onTriggered: window.dispatch("archive.add-files") }
            Tk.MenuItem { text: "Add F&older…"; shortcut: "Ctrl+Shift+F"; enabled: window.menuEnabled["archive.add-folder"]; onTriggered: window.dispatch("archive.add-folder") }
            Tk.MenuSeparator { }
            Tk.MenuItem { text: "&Test Integrity"; shortcut: "Ctrl+T"; enabled: window.menuEnabled["archive.test"]; onTriggered: window.dispatch("archive.test") }
            Tk.MenuItem { text: "&Reload"; shortcut: "F5"; enabled: window.menuEnabled["archive.reload"]; onTriggered: window.dispatch("archive.reload") }
        }
        Tk.Menu {
            title: "&View"
            Tk.MenuItem { text: "&Up One Folder"; shortcut: "Alt+Up"; enabled: window.menuEnabled["view.up"]; onTriggered: window.dispatch("view.up") }
            Tk.MenuItem { text: "&Next Tab"; shortcut: "Ctrl+Tab"; enabled: window.menuEnabled["view.next-tab"]; onTriggered: window.dispatch("view.next-tab") }
            Tk.MenuItem { text: "&Previous Tab"; shortcut: "Ctrl+Shift+Tab"; enabled: window.menuEnabled["view.prev-tab"]; onTriggered: window.dispatch("view.prev-tab") }
            Tk.MenuSeparator { }
            Tk.MenuItem { objectName: "menu_view.details"; text: "&Details Panel"; shortcut: "Ctrl+B"; checkable: true; checked: window.detailsVisible; onTriggered: window.detailsVisible = checked }
            Tk.MenuItem { text: "&Toolbar"; checkable: true; checked: window.toolBarsVisible; onTriggered: window.toolBarsVisible = checked }
            Tk.MenuItem { text: "&Status Bar"; checkable: true; checked: window.statusBarVisible; onTriggered: window.statusBarVisible = checked }
        }
        Tk.Menu {
            title: "&Tools"
            Tk.MenuItem { text: "&Formats and Backends…"; onTriggered: window.dispatch("tools.backends") }
            Tk.MenuSeparator { }
            Tk.Menu {
                id: overwriteMenu
                title: "When Extracting &Over Files"
                Instantiator {
                    model: [{ t: "&Ask Me", v: "ask" }, { t: "&Replace", v: "overwrite" }, { t: "Replace if &Newer", v: "newer" },
                            { t: "&Keep Both", v: "rename" }, { t: "&Skip", v: "skip" }]
                    delegate: Tk.MenuItem {
                        required property var modelData
                        text: modelData.t
                        checkable: true
                        radio: true
                        checked: App.overwritePolicy === modelData.v
                        onTriggered: App.overwritePolicy = modelData.v
                    }
                    onObjectAdded: function(index, object) { overwriteMenu.insertItem(index, object) }
                    onObjectRemoved: function(index, object) { overwriteMenu.removeItem(object) }
                }
            }
            Tk.MenuItem { text: "&Open Folder After Extracting"; checkable: true; checked: App.openAfterExtract; onTriggered: App.openAfterExtract = checked }
        }
        Tk.Menu {
            title: "&Help"
            Tk.MenuItem { text: "&Supported Formats"; shortcut: "F1"; onTriggered: window.dispatch("help.formats") }
            Tk.MenuItem { text: "&About QindaArchive"; onTriggered: window.dispatch("help.about") }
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
