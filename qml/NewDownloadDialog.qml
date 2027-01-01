// NewDownloadDialog: paste one or many links (one per line, `out=name` optional), pick the folder, queue and
// connections, see what each line resolves to (name, size, file count), then add them all. When exactly one line
// resolves to several files (a torrent, a share link) its files can be picked; the pick goes to that line only, and
// every other multi-file line goes in with all its files, so none of them stops to ask again. A link a parse
// plugin takes shows that plugin's upstream state (可用 / 需登录 / ...) under the editor.
import QtQuick
import QtQuick.Controls.Basic as B
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Dialog {
    id: dlg
    parent: B.Overlay.overlay
    title: qsTr("新建下载")
    text: qsTr("每行一个链接: http(s) / ftp / magnet / ed2k / .torrent / 网盘分享 (如夸克), 可在后面加 out=文件名")
    iconName: "download"
    dialogWidth: 680

    property var items: []
    property bool resolving: false
    readonly property var connectionChoices: [1, 4, 8, 16, 32]
    readonly property int lineCount: editor.text.split("\n").filter(l => l.trim() !== "" && l.trim()[0] !== "#").length
    readonly property int multiCount: items.filter(i => (i.files || []).length > 0).length
    // The line whose files can be picked: the only multi-file line, else none (-1).
    readonly property int pickLine: multiCount === 1 ? items.findIndex(i => (i.files || []).length > 0) : -1
    readonly property var torrent: pickLine >= 0 ? items[pickLine] : null
    readonly property bool filesOnly: items.length === 1 && !!torrent
    readonly property real totalSize: items.reduce((s, i) => s + Math.max(0, i.size), 0)
    property var torrentFiles: []
    // Share links whose preview says they need an extraction code (提取码); the code goes on as ?pwd=.
    readonly property var lockedSources: items.filter(i => i.needsPasscode).map(i => i.source)
    property var upstream: ({})
    property string previewedText: ""   // the text `items` answers for
    signal added(int count)

    function openWith(text) {
        editor.text = app.normalizeLinks(text)
        passcode.text = ""
        dirField.text = app.setting("download/dir")
        const c = connectionChoices.indexOf(Number(app.setting("download/connections")))
        connections.currentIndex = c >= 0 ? c : 2
        queue.currentIndex = 0
        items = []
        torrentFiles = []
        previewedText = ""
        open()
        editor.textArea.forceActiveFocus()
        if (text !== "") previewNow()
    }
    function linksWithCode() {
        return app.withPasscode(app.normalizeLinks(editor.text), passcode.text, lockedSources)
    }
    function applyPasscode() {
        if (passcode.text.trim() === "") return
        editor.text = linksWithCode()   // the preview runs again and checks the code
    }
    function previewNow() {
        resolving = true
        previewedText = editor.text
        app.preview(editor.text)
    }
    function submit() {
        const options = { maxConnections: connectionChoices[connections.currentIndex] }
        // Each line the preview showed as multi-file goes in with its own files (all of them unless picked here),
        // so its task does not stop to ask again. A stale preview sends nothing and the tasks ask.
        if (!resolving && previewedText === editor.text && items.length === lineCount)
            options.wantedByLine = items.map((it, i) => i === pickLine
                ? torrentFiles.filter(f => f.wanted).map(f => f.index)
                : (it.files || []).length > 0 ? it.files.map(f => f.index) : null)
        const q = app.queues[queue.currentIndex]
        const ids = app.add(linksWithCode(), dirField.text, q ? q.name : "", options)
        close()
        dlg.added(ids.length)
    }

    Connections {
        target: app
        function onPreviewReady(result) {
            dlg.resolving = false
            dlg.items = result
            const multi = result.filter(i => (i.files || []).length > 0)
            dlg.torrentFiles = multi.length === 1 ? multi[0].files.map(f => Object.assign({}, f)) : []
        }
    }
    Timer { id: debounce; interval: 450; onTriggered: dlg.previewNow() }

    function refreshUpstream() {
        const before = dlg.upstream.pluginId
        dlg.upstream = app.upstreams.statusForUrl(editor.text)
        if (dlg.upstream.pluginId && dlg.upstream.pluginId !== before && !dlg.upstream.checked)
            app.upstreams.checkPlugin(dlg.upstream.pluginId)
    }
    Connections {
        target: app.upstreams
        function onDataChanged() { dlg.refreshUpstream() }
        function onModelReset() { dlg.refreshUpstream() }
    }

    CodeEditor {
        id: editor
        Layout.fillWidth: true
        Layout.preferredHeight: 116
        placeholderText: "https://example.com/file.zip\nmagnet:?xt=urn:btih:…"
        onTextChanged: { debounce.restart(); dlg.refreshUpstream() }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: !!dlg.upstream.pluginId
        spacing: Theme.space2
        Badge { dot: true; tone: dlg.upstream.tone || "neutral"; text: (dlg.upstream.pluginName || "") + " · " + (dlg.upstream.stateText || "") }
        Text {
            Layout.fillWidth: true
            text: dlg.upstream.detail || ""
            color: Theme.mutedForeground
            font.pixelSize: Theme.fontCaption
            elide: Text.ElideRight
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: dlg.lockedSources.length > 0
        spacing: Theme.space2
        TextField {
            id: passcode
            Layout.fillWidth: true
            iconName: "key"
            placeholderText: qsTr("这个分享需要提取码")
            onAccepted: dlg.applyPasscode()
        }
        Button { text: qsTr("验证"); enabled: passcode.text.trim() !== ""; onClicked: dlg.applyPasscode() }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.space2
        TextField {
            id: dirField
            Layout.fillWidth: true
            iconName: "folder"
            placeholderText: qsTr("保存到")
        }
        Button { text: qsTr("浏览…"); iconName: "folder-open"
                 onClicked: picker.chooseFolder(qsTr("选择保存目录"), dirField.text, p => { if (p) dirField.text = p }) }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.space3
        Text { text: qsTr("队列"); color: Theme.mutedForeground; font.pixelSize: Theme.fontSmall }
        SegmentedControl {
            id: queue
            size: "sm"
            model: app.queues.map(q => Fmt.queueTitle(q.name))
        }
        Item { Layout.fillWidth: true }
        Text { text: qsTr("连接数"); color: Theme.mutedForeground; font.pixelSize: Theme.fontSmall }
        SegmentedControl {
            id: connections
            size: "sm"
            model: dlg.connectionChoices.map(String)
            currentIndex: 2
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(previewCol.implicitHeight + Theme.space3 * 2, 330)
        visible: dlg.lineCount > 0
        radius: Theme.radiusMd
        color: Theme.muted
        border.color: Theme.border
        clip: true

        ColumnLayout {
            id: previewCol
            anchors.fill: parent
            anchors.margins: Theme.space3
            spacing: Theme.space2

            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: dlg.resolving ? qsTr("正在解析 %1 个链接…").arg(dlg.lineCount)
                                        : dlg.totalSize > 0
                                          ? qsTr("预览 · %1 项 · %2").arg(dlg.items.length).arg(Fmt.bytes(dlg.totalSize, HxUtil.formatBytes))
                                          : qsTr("预览 · %1 项").arg(dlg.items.length)
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                    font.weight: Font.DemiBold
                }
                Spinner { visible: dlg.resolving; size: 14 }
            }
            Repeater {
                model: dlg.filesOnly ? [] : dlg.items.slice(0, 5)
                RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.space2
                    readonly property int fileCount: (modelData.files || []).length
                    Icon {
                        name: modelData.source.indexOf("magnet:") === 0 ? "magnet" : fileCount > 0 ? "folder" : Fmt.fileIcon(modelData.name)
                        size: 14
                        color: Theme.mutedForeground
                    }
                    Text {
                        Layout.fillWidth: true
                        text: modelData.name
                        color: modelData.error ? Theme.destructive : Theme.foreground
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideMiddle
                    }
                    Text {
                        text: modelData.error
                              || (fileCount > 0 ? qsTr("%1 个文件 · %2").arg(fileCount).arg(Fmt.bytes(modelData.size, HxUtil.formatBytes))
                                  : (modelData.fileCount > 1 ? qsTr("%1 项 · ").arg(modelData.fileCount) : "")
                                    + Fmt.bytes(modelData.size, HxUtil.formatBytes))
                        color: Theme.mutedForeground
                        font.pixelSize: Theme.fontSmall
                        font.features: { "tnum": 1 }
                    }
                }
            }
            Text {
                visible: !dlg.filesOnly && dlg.items.length > 5
                text: qsTr("另有 %1 项").arg(dlg.items.length - 5)
                color: Theme.textFaint
                font.pixelSize: Theme.fontCaption
            }
            Text {
                Layout.fillWidth: true
                visible: !!dlg.torrent && !dlg.filesOnly
                text: qsTr("选择文件 · %1").arg(dlg.torrent ? dlg.torrent.name : "")
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontCaption
                font.weight: Font.DemiBold
                elide: Text.ElideMiddle
            }
            FileSelectList {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: !!dlg.torrent
                files: dlg.torrentFiles
                onToggled: (index, wanted) => {
                    const copy = dlg.torrentFiles.slice()
                    copy[copy.findIndex(f => f.index === index)] = Object.assign({}, copy.find(f => f.index === index), { wanted: wanted })
                    dlg.torrentFiles = copy
                }
            }
        }
    }

    function addTorrentFiles(paths) {
        if (!paths) return
        const head = editor.text.trim()
        editor.text = (head ? head + "\n" : "") + paths
    }

    buttons: [
        Button { text: qsTr("打开种子…"); iconName: "magnet"
                 onClicked: picker.openFiles(qsTr("打开种子文件"), "", [{ name: qsTr("种子文件"), patterns: ["*.torrent"] }],
                                             true, dlg.addTorrentFiles) },
        Button { text: qsTr("取消"); onClicked: dlg.close() },
        Button {
            kind: "primary"
            iconName: "download"
            text: dlg.lineCount > 1 ? qsTr("下载 %1 项").arg(dlg.lineCount) : qsTr("下载")
            enabled: dlg.lineCount > 0
            onClicked: dlg.submit()
        }
    ]
}
