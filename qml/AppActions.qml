// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Every user action and the dialogs behind them, shared by the main window
// and the batch window. Views call these functions; nothing here owns state
// that C++ does not (documents, jobs and settings live in App).
Item {
    id: actions
    objectName: "appActions"
    property var hostWindow: null
    readonly property var doc: App.current
    readonly property bool hasDoc: doc !== null && doc.state === "ready"
    readonly property int selectionCount: hasDoc ? doc.entries.selectionCount : 0
    property alias files: fileRequests
    property alias toast: toast
    signal focusListRequested()

    FileRequests { id: fileRequests; hostWindow: actions.hostWindow }

    // --- Actions ---------------------------------------------------------------
    function openArchives() { fileRequests.openArchives(function(paths) { for (const p of paths) App.open(p) }) }
    function newArchive(paths) { createDialog.open_(paths || [], null) }
    function convert() { if (hasDoc) createDialog.open_([], doc) }
    function extract(selection) { if (hasDoc) { extractDialog.doc = doc; extractDialog.archives = []; extractDialog.open_(selection) } }
    function extractArchives(paths) { extractDialog.doc = null; extractDialog.archives = paths; extractDialog.open_(false) }
    function extractHere() { if (hasDoc) doc.extractHere() }
    function test() { if (hasDoc && doc.canTest) doc.test() }
    function showProperties() { if (hasDoc) { propertiesDialog.doc = doc; propertiesDialog.open() } }
    function showBackends() { backendsDialog.open() }
    function showAbout() { aboutDialog.open() }
    function addFiles() {
        if (!hasDoc || !doc.canAdd) return
        const target = doc
        const folder = doc.currentFolder
        fileRequests.chooseFiles("Add files to " + doc.fileName, function(paths) { target.addPaths(paths, folder) })
    }
    function addFolder() {
        if (!hasDoc || !doc.canAdd) return
        const target = doc
        const folder = doc.currentFolder
        fileRequests.chooseFolder("Add folder to " + doc.fileName, App.homeDir, function(paths) { target.addPaths(paths, folder) })
    }
    function addDropped(urls, folder) {
        const paths = App.toLocalPaths(urls)
        if (paths.length === 0) return
        if (!hasDoc || !doc.canAdd) {
            const archives = paths.filter(p => App.isArchive(p))
            if (archives.length > 0) { for (const a of archives) App.open(a) }
            else notify("This archive is read-only", "The installed backends cannot add files to " + (doc ? doc.formatName : "it") + " archives.", "warning")
            return
        }
        addConfirm.paths = paths
        addConfirm.folder = folder
        addConfirm.target = doc
        addConfirm.open()
    }
    function droppedOnWindow(urls) {
        const paths = App.toLocalPaths(urls)
        if (paths.length === 0) return
        const archives = paths.filter(p => App.isArchive(p))
        if (archives.length === paths.length) { for (const a of archives) App.open(a) }
        else newArchive(paths)
    }
    function newFolder() {
        if (!hasDoc || !doc.canAdd) return
        namePrompt.mode = "folder"
        namePrompt.title = "New folder"
        namePrompt.subtitle = doc.currentFolder.length > 0 ? "In " + doc.currentFolder : "At the top of the archive"
        namePrompt.text = "New Folder"
        namePrompt.open()
    }
    function rename() {
        if (!hasDoc || !doc.canRename || selectionCount !== 1) return
        namePrompt.mode = "rename"
        namePrompt.path = doc.selectedPaths()[0]
        namePrompt.title = "Rename"
        namePrompt.subtitle = namePrompt.path
        namePrompt.text = namePrompt.path.split("/").pop()
        namePrompt.open()
    }
    function deleteSelected() {
        if (!hasDoc || !doc.canDelete || selectionCount === 0) return
        deleteConfirm.paths = doc.selectedPaths()
        deleteConfirm.target = doc
        deleteConfirm.open()
    }
    function copyText(text) {
        clipboardHelper.text = text
        clipboardHelper.selectAll()
        clipboardHelper.copy()
        notify("Copied", text, "info")
    }
    function notify(title, message, variant) {
        toast.title = title
        toast.message = message
        toast.variant = variant === "danger" ? "danger" : variant === "warning" ? "warning" : variant === "success" ? "success" : "info"
        toast.show()
    }

    // --- Prompts from running jobs -------------------------------------------
    Connections {
        target: App
        function onPromptJobChanged() {
            const job = App.promptJob
            if (!job) return
            if (job.prompt === "password" && !passwordDialog.opened) { passwordDialog.job = job; passwordDialog.open() }
            else if (job.prompt === "conflict" && !conflictDialog.opened) { conflictDialog.job = job; conflictDialog.open() }
        }
        function onNotify(title, text, variant) { actions.notify(title, text, variant) }
        function onCreateRequested(paths) { actions.newArchive(paths) }
        function onExtractRequested(paths) { actions.extractArchives(paths) }
    }

    TextEdit { id: clipboardHelper; visible: false }

    // --- Dialogs ---------------------------------------------------------------
    ExtractDialog { id: extractDialog; files: fileRequests }
    CreateDialog { id: createDialog; files: fileRequests }
    PasswordDialog { id: passwordDialog }
    ConflictDialog { id: conflictDialog }
    PropertiesDialog { id: propertiesDialog }
    BackendsDialog { id: backendsDialog }

    Tk.PromptDialog {
        id: namePrompt
        objectName: "namePrompt"
        property string mode: "rename"
        property string path: ""
        label: mode === "rename" ? "New name" : "Folder name"
        primaryText: mode === "rename" ? "Rename" : "Create"
        secondaryText: "Cancel"
        onAccepted: {
            if (!actions.hasDoc) return
            if (mode === "rename") actions.doc.renameEntry(path, text)
            else actions.doc.newFolder(text)
        }
    }
    Tk.MessageDialog {
        id: deleteConfirm
        objectName: "deleteConfirm"
        property var paths: []
        property var target: null
        variant: "danger"
        title: "Delete from archive?"
        text: paths.length === 1 ? "“" + paths[0] + "” will be removed from " + (target ? target.fileName : "the archive") + ". This cannot be undone."
                                 : paths.length + " items will be removed from " + (target ? target.fileName : "the archive") + ". This cannot be undone."
        primaryText: "Delete"
        secondaryText: "Cancel"
        destructive: true
        onAccepted: if (target) target.deletePaths(paths)
    }
    Tk.MessageDialog {
        id: addConfirm
        objectName: "addConfirm"
        property var paths: []
        property string folder: ""
        property var target: null
        variant: "question"
        title: "Add to archive?"
        text: (paths.length === 1 ? "“" + App.fileName(paths[0]) + "”" : paths.length + " items")
              + " will be added to " + (folder.length > 0 ? "“" + folder + "” in " : "") + (target ? target.fileName : "the archive") + "."
        primaryText: "Add"
        secondaryText: "Cancel"
        onAccepted: if (target) target.addPaths(paths, folder)
    }
    Tk.MessageDialog {
        id: aboutDialog
        variant: "info"
        iconName: "archive"
        title: "About QindaArchive"
        text: "QindaArchive " + App.version + " — archive manager for the QindaQt desktop, built with QindaTK.\n\n"
              + App.supportMatrix.filter(f => f.read).length + " formats readable and "
              + App.supportMatrix.filter(f => f.write).length + " writable with the installed backends ("
              + App.backends.filter(b => b.available).map(b => b.name).join(", ") + ")."
        primaryText: "Close"
        secondaryText: ""
        tertiaryText: "Formats…"
        onTertiary: { close(); actions.showBackends() }
    }

    Tk.Toast {
        id: toast
        objectName: "toast"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Tk.Theme.space.lg
        z: 100
    }
}
