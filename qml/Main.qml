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

    // --- Menus: one catalog (src/app/menu_catalog.cpp) for the desktop's global
    // menu, the in-window fallback bar and every shortcut. All three call
    // Menu.activate(id); the coordinator refuses disabled ids and emits
    // Menu.triggered(id), which dispatch() runs.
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
        default:
            if (id.startsWith("file.recent-")) {
                const path = Menu.recentPath(Number(id.slice(12)) - 1)
                if (path.length > 0) App.open(path)
            }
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
    readonly property var menuChecked: ({
        "view.details": detailsVisible, "view.toolbar": toolBarsVisible,
        "view.statusbar": statusBarVisible, "tools.open-after": App.openAfterExtract
    })
    function syncMenu() { Menu.applyState(menuEnabled, menuChecked) }
    onMenuEnabledChanged: syncMenu()
    onMenuCheckedChanged: syncMenu()
    Component.onCompleted: syncMenu()
    Connections {
        target: Menu
        function onTriggered(actionId) { window.dispatch(actionId) }
    }
    property var shortcutList: Menu.shortcuts()
    Connections {
        target: Menu
        function onMenusChanged() { window.shortcutList = Menu.shortcuts() }
    }
    Instantiator {
        model: window.shortcutList
        delegate: Shortcut {
            required property var modelData
            sequence: modelData.shortcut
            context: Qt.WindowShortcut
            onActivated: Menu.activate(modelData.id)
        }
    }

    menuBar: AppMenuBar {
        visible: Menu.inWindowMenuVisible
        menusModel: Menu.menus
        onActivated: function(actionId) { Menu.activate(actionId) }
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
