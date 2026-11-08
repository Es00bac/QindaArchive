// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QindaTK as Tk
// Extract everything or the selection of the current archive, or (batch
// mode) a list of archive files, to a chosen folder.
Tk.Dialog {
    id: dialog
    objectName: "extractDialog"
    property var doc: null                  // ArchiveDocument, or null with `archives`
    property var archives: []               // batch mode: archive paths
    property bool selectionOnly: false
    property var files: null                // FileRequests
    readonly property int selectionCount: doc ? doc.entries.selectionCount : 0
    readonly property bool useSelection: selectionOnly && selectionCount > 0 && scope.currentIndex === 1
    signal extracted(var job)

    title: doc ? "Extract from " + doc.fileName
               : (archives.length === 1 ? "Extract " + App.fileName(archives[0]) : "Extract " + archives.length + " archives")
    subtitle: "Choose where the files go"
    primaryText: "Extract"
    secondaryText: "Cancel"
    primaryEnabled: destination.text.trim().length > 0
    dialogWidth: Tk.Theme.size.dialogWidth * 1.35

    function baseFolder() {
        if (doc) return doc.archiveDir
        if (archives.length > 0) return App.parentDir(archives[0])
        return App.homeDir
    }
    function open_(selection) {
        selectionOnly = selection
        scope.currentIndex = selection && selectionCount > 0 ? 1 : 0
        if (doc) {
            const smart = doc.smartDestination
            destination.text = selection ? baseFolder() : (subfolder.checked ? smart : baseFolder())
        } else {
            destination.text = App.lastExtractDir.length > 0 ? App.lastExtractDir : baseFolder()
        }
        subfolder.checked = doc ? doc.smartCreatesFolder : true
        refreshDestination()
        open()
    }
    function refreshDestination() {
        if (!doc || useSelection)
            return
        destination.text = subfolder.checked ? doc.smartDestination : doc.archiveDir
    }

    onAccepted: {
        const dest = destination.text.trim()
        App.lastExtractDir = useSelection || !doc ? dest : App.parentDir(dest)
        App.overwritePolicy = policy.currentValue
        App.openAfterExtract = openAfter.checked
        if (doc) {
            const job = doc.extract(dest, {
                paths: useSelection ? doc.selectedPaths() : [],
                keepPaths: keepPaths.checked,
                overwrite: policy.currentValue,
                openAfter: openAfter.checked,
                permissions: permissions.checked
            })
            extracted(job)
        } else {
            App.extractFiles(archives, dest)
        }
    }

    Tk.Flex {
        direction: Tk.Flex.Column
        gap: Tk.Theme.space.md

        Tk.Segmented {
            id: scope
            objectName: "extractScope"
            visible: dialog.doc !== null && dialog.selectionCount > 0
            model: ["All files", "Selected (" + dialog.selectionCount + ")"]
            onActivated: dialog.refreshDestination()
        }

        Tk.Overline { title: "Destination" }
        Tk.Flex {
            gap: Tk.Theme.space.sm
            Tk.TextField {
                id: destination
                objectName: "extractDestination"
                Tk.Flex.grow: 1
                mono: true
                iconName: "folder"
                tooltip: "Destination folder (created if missing)"
            }
            Tk.Button {
                text: "Browse…"
                onClicked: dialog.files.chooseFolder("Extract to", destination.text, function(paths) {
                    destination.text = paths[0]
                    if (dialog.doc && !dialog.useSelection && subfolder.checked && dialog.doc.smartCreatesFolder)
                        destination.text = paths[0] + "/" + dialog.doc.smartDestination.split("/").pop()
                })
            }
        }
        Tk.Flex {
            gap: Tk.Theme.space.sm
            wrap: Tk.Flex.Wrap
            Tk.Chip {
                small: true
                text: "Next to archive"
                iconName: "folder"
                onClicked: { subfolder.checked = dialog.doc ? dialog.doc.smartCreatesFolder : true; destination.text = dialog.baseFolder(); dialog.refreshDestination() }
            }
            Tk.Chip {
                small: true
                visible: App.lastExtractDir.length > 0
                text: "Last used"
                iconName: "history"
                tooltip: App.lastExtractDir
                onClicked: destination.text = App.lastExtractDir
            }
            Tk.Chip {
                small: true
                text: "Home"
                iconName: "folder"
                onClicked: destination.text = App.homeDir
            }
        }
        Tk.CheckBox {
            id: subfolder
            visible: dialog.doc !== null && !dialog.useSelection
            text: dialog.doc ? "Put the files in a folder named “" + dialog.doc.smartDestination.split("/").pop() + "”" : ""
            tooltip: "Recommended when the archive has several items at its top level"
            onToggled: dialog.refreshDestination()
        }
        Tk.CheckBox {
            id: keepPaths
            visible: dialog.useSelection
            text: "Keep the archive's folder structure for the selected items"
        }

        Tk.Overline { title: "Options" }
        Tk.Flex {
            align: Tk.Flex.Center
            gap: Tk.Theme.space.md
            Tk.Label { text: "When a file exists"; Tk.Flex.grow: 1 }
            Tk.ComboBox {
                id: policy
                objectName: "extractPolicy"
                implicitWidth: Tk.Theme.size.fieldWidth * 1.7
                textRole: "text"
                valueRole: "value"
                model: [
                    { text: "Ask me", value: "ask" },
                    { text: "Replace", value: "overwrite" },
                    { text: "Replace if newer", value: "newer" },
                    { text: "Keep both (rename)", value: "rename" },
                    { text: "Skip", value: "skip" }
                ]
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(App.overwritePolicy))
            }
        }
        Tk.CheckBox { id: permissions; text: "Restore file permissions"; checked: true }
        Tk.CheckBox { id: openAfter; text: "Open the folder when done"; checked: App.openAfterExtract }
    }
}
