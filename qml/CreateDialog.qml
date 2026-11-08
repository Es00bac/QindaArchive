// SPDX-License-Identifier: LGPL-3.0-or-later
import QtQuick
import QtQuick.Templates as T
import QindaTK as Tk
// New archive from files and folders, or (mode "convert") re-pack the open
// archive in another format. Options shown follow what the installed
// backends can do for the chosen format.
Tk.Dialog {
    id: dialog
    objectName: "createDialog"
    property string mode: "create"          // "create" | "convert"
    property var doc: null                  // convert source
    property var paths: []
    property var files: null                // FileRequests
    readonly property var formats: App.createFormats
    readonly property var format: formats.length > 0 && formatBox.currentIndex >= 0 ? formats[formatBox.currentIndex] : ({})
    readonly property bool singleBlocked: format.singleFile === true && mode === "create"
                                          && (paths.length !== 1 || isFolder)
    property bool isFolder: false
    readonly property string outputPath: folder.text.replace(/\/+$/, "") + "/" + name.text.trim()
    readonly property bool exists: name.text.trim().length > 0 && App.exists(outputPath)
    readonly property bool passwordOk: !usePassword.checked || (password.text.length > 0 && password.text === confirm.text)
    signal created(var job)

    title: mode === "convert" ? "Convert " + (doc ? doc.fileName : "") : "New Archive"
    subtitle: mode === "convert" ? "Re-pack the contents in another format"
                                 : (paths.length === 0 ? "Choose files to compress"
                                    : paths.length === 1 ? App.fileName(paths[0]) : paths.length + " items")
    primaryText: mode === "convert" ? "Convert" : "Create"
    secondaryText: "Cancel"
    primaryEnabled: name.text.trim().length > 0 && (mode === "convert" || paths.length > 0) && !singleBlocked
                    && passwordOk && (!exists || replace.checked) && format.canCreate === true
    dialogWidth: Tk.Theme.size.dialogWidth * 1.45

    function open_(items, fromDoc) {
        paths = items || []
        doc = fromDoc || null
        mode = fromDoc ? "convert" : "create"
        isFolder = false
        let wanted = mode === "convert" ? "7z" : App.lastFormat
        let index = 0
        for (let i = 0; i < formats.length; ++i)
            if (formats[i].id === wanted) index = i
        formatBox.currentIndex = index
        const seed = mode === "convert" ? [doc.path] : paths
        const s = App.suggestCreate(seed, formats[index].id)
        folder.text = s.folder
        name.text = mode === "convert" ? App.withSuffix(App.fileName(doc.path).replace(/\.[^.]*$/, ""), formats[index].id) : s.name
        usePassword.checked = false
        password.text = ""
        confirm.text = ""
        replace.checked = false
        applyDefaults()
        open()
        name.forceActiveFocus()
    }
    function applyDefaults() {
        level.value = format.defaultLevel >= 0 ? format.defaultLevel : 5
        method.currentIndex = 0
    }
    function onFormatPicked() {
        if (name.text.length > 0)
            name.text = App.withSuffix(name.text, format.id)
        applyDefaults()
    }
    function volumeBytesMB() {
        const v = volumes.currentValue
        if (v === "custom") return Number(customVolume.text) || 0
        return Number(v) || 0
    }

    onAccepted: {
        const opts = {
            output: outputPath,
            format: format.id,
            level: format.hasLevels ? Math.round(level.value) : -1,
            method: format.methods && format.methods.length > 0 ? format.methods[method.currentIndex].value : "",
            solid: solid.checked,
            password: usePassword.checked ? password.text : "",
            encryptHeaders: usePassword.checked && encryptNames.checked,
            encryptionMethod: zipCrypto.checked ? "zipcrypto" : "aes256",
            volumeSizeMB: format.canVolumes ? volumeBytesMB() : 0,
            replace: replace.checked,
            openAfter: openAfter.checked
        }
        password.text = ""
        confirm.text = ""
        if (mode === "convert") {
            created(doc.convert(opts.output, opts.format, opts))
        } else {
            opts.paths = paths
            created(App.createArchive(opts))
        }
    }

    Tk.Flex {
        direction: Tk.Flex.Column
        gap: Tk.Theme.space.md

        Tk.Flex {
            visible: dialog.mode === "create"
            align: Tk.Flex.Center
            gap: Tk.Theme.space.sm
            Tk.Icon { name: "files"; color: Tk.Theme.color.textMuted }
            Tk.Label {
                Tk.Flex.grow: 1
                Tk.Flex.shrink: 1
                Tk.Flex.minWidth: 0
                text: dialog.paths.length === 0 ? "No files chosen" : dialog.paths.map(p => App.fileName(p)).join(", ")
                muted: dialog.paths.length === 0
            }
            Tk.Button { text: "Add Files…"; small: true; onClicked: dialog.files.chooseFiles("Files to compress", function(p) { dialog.paths = dialog.paths.concat(p) }) }
            Tk.Button { text: "Add Folder…"; small: true; onClicked: dialog.files.chooseFolder("Folder to compress", App.homeDir, function(p) { dialog.paths = dialog.paths.concat(p) }) }
        }

        Tk.Grid {
            columns: "auto 1fr"
            columnGap: Tk.Theme.space.md
            rowGap: Tk.Theme.space.sm
            alignItems: Tk.Grid.Center
            Tk.Label { text: "Format" }
            Tk.ComboBox {
                id: formatBox
                objectName: "createFormat"
                model: dialog.formats.map(f => f.name + "  (" + f.suffix + ")")
                onActivated: dialog.onFormatPicked()
                tooltip: "Archive format"
            }
            Tk.Label { text: "Name" }
            Tk.TextField { id: name; objectName: "createName"; mono: true; tooltip: "File name of the new archive" }
            Tk.Label { text: "Folder" }
            Tk.Flex {
                gap: Tk.Theme.space.sm
                Tk.TextField { id: folder; objectName: "createFolder"; mono: true; Tk.Flex.grow: 1; iconName: "folder"; tooltip: "Where the archive is saved" }
                Tk.Button { text: "Browse…"; onClicked: dialog.files.chooseFolder("Save archive in", folder.text, function(p) { folder.text = p[0] }) }
            }
        }
        Tk.Caption {
            text: dialog.format.description || ""
            wrapMode: Text.Wrap
        }
        Tk.Notice {
            visible: dialog.singleBlocked
            variant: "warning"
            text: (dialog.format.name || "") + " holds a single file. Pick “Tar + " + (dialog.format.name || "") + "” to compress folders or several files."
        }
        Tk.Notice {
            visible: dialog.exists
            variant: "warning"
            text: "A file with this name already exists."
        }
        Tk.CheckBox { id: replace; visible: dialog.exists; text: "Replace the existing file"; small: true }

        Tk.Overline { title: "Compression"; visible: dialog.format.hasLevels || (dialog.format.methods && dialog.format.methods.length > 0) }
        Tk.Flex {
            visible: dialog.format.hasLevels === true
            align: Tk.Flex.Center
            gap: Tk.Theme.space.md
            Tk.Label { text: "Level" }
            Tk.Slider {
                id: level
                objectName: "createLevel"
                Tk.Flex.grow: 1
                from: 0; to: 9; stepSize: 1
                snapMode: T.Slider.SnapAlways
                tooltip: "0 stores without compression, 9 is the smallest and slowest"
            }
            Tk.Mono {
                Tk.Flex.basis: Tk.Theme.size.fieldWidth
                text: ["Store", "Fastest", "Fast", "Fast", "Normal", "Normal", "Good", "Maximum", "Maximum", "Ultra"][Math.round(level.value)]
            }
        }
        Tk.Flex {
            visible: dialog.format.methods !== undefined && dialog.format.methods.length > 0
            align: Tk.Flex.Center
            gap: Tk.Theme.space.md
            Tk.Label { text: "Method"; Tk.Flex.grow: 1 }
            Tk.ComboBox {
                id: method
                implicitWidth: Tk.Theme.size.fieldWidth * 1.5
                model: dialog.format.methods ? dialog.format.methods.map(m => m.text) : []
            }
        }
        Tk.CheckBox {
            id: solid
            visible: dialog.format.canSolid === true
            checked: true
            text: "Solid archive (smaller, slower to update)"
        }

        Tk.Overline { title: "Protection" }
        Tk.Caption {
            visible: dialog.format.canEncrypt !== true
            text: (dialog.format.name || "This format") + " cannot be password protected with the installed backends. Choose 7z or ZIP for encryption."
            wrapMode: Text.Wrap
        }
        Tk.CheckBox { id: usePassword; visible: dialog.format.canEncrypt === true; text: "Protect with a password" }
        Tk.Flex {
            visible: usePassword.checked && dialog.format.canEncrypt === true
            direction: Tk.Flex.Column
            gap: Tk.Theme.space.sm
            Tk.TextField { id: password; objectName: "createPassword"; echoMode: TextInput.Password; placeholderText: "Password"; iconName: "lock"; tooltip: "Password" }
            Tk.TextField {
                id: confirm
                echoMode: TextInput.Password
                placeholderText: "Repeat password"
                error: confirm.text.length > 0 && confirm.text !== password.text
                tooltip: "Repeat the password"
            }
            Tk.CheckBox {
                id: encryptNames
                visible: dialog.format.canEncryptHeaders === true
                checked: true
                text: "Also hide file names (encrypt the listing)"
            }
            Tk.CheckBox {
                id: zipCrypto
                visible: dialog.format.id === "zip"
                text: "Use legacy ZipCrypto (weak; only for very old unzip tools)"
            }
        }

        Tk.Flex {
            visible: dialog.format.canVolumes === true
            align: Tk.Flex.Center
            gap: Tk.Theme.space.md
            Tk.Label { text: "Split into volumes"; Tk.Flex.grow: 1 }
            Tk.ComboBox {
                id: volumes
                implicitWidth: Tk.Theme.size.fieldWidth * 1.6
                textRole: "text"
                valueRole: "value"
                model: [
                    { text: "Don't split", value: "0" },
                    { text: "10 MB", value: "10" },
                    { text: "100 MB", value: "100" },
                    { text: "700 MB (CD)", value: "700" },
                    { text: "4092 MB (FAT32)", value: "4092" },
                    { text: "4480 MB (DVD)", value: "4480" },
                    { text: "Custom…", value: "custom" }
                ]
            }
            Tk.TextField {
                id: customVolume
                visible: volumes.currentValue === "custom"
                implicitWidth: Tk.Theme.size.fieldWidth * 0.8
                placeholderText: "MB"
                validator: DoubleValidator { bottom: 0.1 }
            }
        }
        Tk.CheckBox { id: openAfter; text: "Open the new archive when done"; checked: false }
    }
}
