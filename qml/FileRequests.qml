// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Native open/folder/save dialogs through Tk.FileDialogAdapter ("Dialogs",
// injected from C++ with the QFileDialog backend). Callbacks receive local
// paths; cancelled dialogs call nothing.
QtObject {
    id: root
    property var hostWindow: null
    property var pending: ({})

    function request(mode, mimeTypes, title, initialPath, callback) {
        const initial = initialPath ? "file://" + initialPath : ""
        const id = Dialogs.request(mode, mimeTypes || [], initial, title, root.hostWindow)
        if (id) {
            const next = Object.assign({}, root.pending)
            next[id] = callback
            root.pending = next
        }
    }
    function openArchives(callback) {
        request("openMultiple", App.openMimeTypes.concat(["application/octet-stream"]), "Open archives", "", callback)
    }
    function chooseFiles(title, callback) { request("openMultiple", [], title, "", callback) }
    function chooseFolder(title, initialPath, callback) { request("folder", [], title, initialPath, callback) }

    property Connections dialogs: Connections {
        target: Dialogs
        function onFinished(requestId, result) {
            const callback = root.pending[requestId]
            if (!callback)
                return
            const next = Object.assign({}, root.pending)
            delete next[requestId]
            root.pending = next
            if (result.status !== "accepted")
                return
            const paths = []
            for (let i = 0; i < result.encodedUrls.length; ++i)
                paths.push(App.toLocalPath(result.encodedUrls[i]))
            if (paths.length > 0)
                callback(paths)
        }
    }
}
