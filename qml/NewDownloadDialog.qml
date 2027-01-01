// NewDownloadDialog: paste links (one per line, `out=name` optional; opening it empty takes the clipboard when it
// holds only links), see what each line resolves to, rename a file, optionally uncheck files of a multi-file line,
// pick the folder (recent ones one click away), then 下载 (下载 N 项) or 稍后下载. Nothing here has to be answered:
// a multi-file line goes in with all its files unless unchecked, a line with every file unchecked is left out.
// Each line shows what is known of it: 解析中 / 获取元数据 while the preview runs, then its size (and 支持续传 /
// 不支持续传 when the resolver says), or 出错：reason. Enter submits (Ctrl+Enter inside the link box, where Enter
// is a new line); with another button focused, Enter presses that button instead.
// 稍后下载 passes options.startPaused; AppController pauses the new tasks itself.
// A share blob (「链接：… 提取码：…」) becomes its link; a share whose preview says it needs an extraction code
// (提取码) gets a code field, and the code goes on its line as ?pwd=. A link a parse plugin takes shows that
// plugin's upstream state (可用 / 需登录 / …) under the editor.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as B
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Dialog {
    id: dlg
    parent: B.Overlay.overlay
    title: qsTr("新建下载")
    iconName: "download"
    dialogWidth: 720

    property var items: []              // previewReady result, one per link line
    property var picks: []              // per line: null, or a copy of its files with `wanted`
    property var expanded: ({})         // line -> file list shown
    property bool resolving: false
    // Share links whose preview says they need an extraction code (提取码); the code goes on as ?pwd=.
    readonly property var lockedSources: items.filter(i => i.needsPasscode).map(i => i.source)
    property var upstream: ({})
    property string previewedText: ""   // the text `items` answers for
    property int renaming: -1
    property var recent: []             // recent save folders, newest first
    readonly property var connectionChoices: [1, 4, 8, 16, 32]
    readonly property var lines: linkLines(editor.text)
    readonly property int lineCount: lines.length
    readonly property bool fresh: !resolving && previewedText === editor.text && items.length === lineCount
    // lines that go in: all of them, less a previewed multi-file line with every file unchecked
    readonly property var keep: lines.map((l, i) => i).filter(i => !fresh || !picks[i] || picks[i].some(f => f.wanted))
    readonly property real totalSize: fresh ? keep.reduce((s, i) => s + Math.max(0, pickedSize(i)), 0) : 0
    // kept lines (or picked files of a multi-file line) whose size the preview could not tell
    readonly property int unknownCount: fresh ? keep.reduce((s, i) => s + unknownIn(i), 0) : 0
    readonly property string totalText: !fresh ? ""
        : unknownCount === 0 ? qsTr("共 %1 项 · %2").arg(keep.length).arg(HxUtil.formatBytes(totalSize))
        : totalSize > 0 ? qsTr("共 %1 项 · %2 + %3 个未知大小").arg(keep.length).arg(HxUtil.formatBytes(totalSize)).arg(unknownCount)
        : qsTr("共 %1 项 · 大小未知").arg(keep.length)
    readonly property string startText: keep.length > 1 ? qsTr("下载 %1 项").arg(keep.length) : qsTr("下载")
    signal added(int count, bool paused)

    // Non-empty, non-comment lines, trimmed: the lines AppController.add / preview number.
    function linkLines(text) {
        return text.split("\n").map(l => l.trim()).filter(l => l !== "" && l[0] !== "#")
    }
    function isLink(line) {
        const src = line.replace(/\s+out=.*$/, "")
        return /^(https?|ftps?|magnet|ed2k|thunder|flashget|qqdl):/i.test(src)
            || /^(\/|file:\/\/|[A-Za-z]:[\\\/]|\\\\).+\.torrent$/i.test(src)
    }
    // What a line is called before the preview answers: out=, a magnet's dn=, else the last path part.
    function lineName(line) {
        const out = line.match(/\s+out=(.*)$/)
        if (out) return out[1].trim()
        const src = line.replace(/\s+out=.*$/, "")
        const dn = src.match(/[?&]dn=([^&]+)/)
        const raw = dn ? dn[1].replace(/\+/g, " ") : (src.split(/[?#]/)[0].split(/[\\\/]/).filter(p => p !== "").pop() || src)
        try { return decodeURIComponent(raw) } catch (e) { return raw }
    }
    // a magnet or .torrent first has to fetch its metadata; everything else is probed
    function needsMetadata(line) { return /^magnet:/i.test(line) || /\.torrent(\s+out=.*)?$/i.test(line) }
    function unknownIn(i) {
        const p = picks[i]
        if (p) return p.filter(f => f.wanted && f.size < 0).length
        return items[i] && !items[i].error && items[i].size < 0 ? 1 : 0
    }
    function resumeText(item) {
        return item.resumable === true ? qsTr(" · 支持续传") : item.resumable === false ? qsTr(" · 不支持续传") : ""
    }
    // The status a row shows on its right.
    function statusOf(i) {
        if (!fresh) return !resolving ? qsTr("待解析") : needsMetadata(lines[i]) ? qsTr("获取元数据…") : qsTr("解析中…")
        const it = items[i]
        if (it.error) return qsTr("出错：%1").arg(it.error)
        if (it.needsPasscode) return qsTr("需要提取码")
        const p = picks[i]
        if (p) {
            const n = p.filter(f => f.wanted).length
            if (!n) return qsTr("不下载")
            const unknown = unknownIn(i)
            const size = HxUtil.formatBytes(pickedSize(i)) + (unknown ? qsTr(" + %1 个未知大小").arg(unknown) : "")
            return (n < p.length ? qsTr("%1 / %2 个文件 · %3").arg(n).arg(p.length) : qsTr("%1 个文件 · %2").arg(p.length)).arg(size)
        }
        // a site engine's share (夸克) tells how many items it holds without listing them
        const count = it.fileCount > 1 ? qsTr("%1 项 · ").arg(it.fileCount) : ""
        return count + (it.size < 0 ? qsTr("大小未知") : HxUtil.formatBytes(it.size)) + resumeText(it)
    }
    // Enter with a button focused (取消, 浏览…, a chip) presses that button, not 下载.
    function focusedButton() {
        const it = editor.Window.activeFocusItem
        return it && it !== startButton && it instanceof B.AbstractButton ? it : null
    }
    function onEnter() {
        const b = focusedButton()
        if (b) { if (b.enabled) b.clicked(); return }
        submit(true)
    }
    function pickedSize(i) {
        const p = picks[i]
        if (!p) return items[i] ? items[i].size : -1
        return p.filter(f => f.wanted).reduce((s, f) => s + Math.max(0, f.size), 0)
    }
    // The line text with `out=` set to name (or dropped when name is empty).
    function withName(line, name) {
        const src = line.replace(/\s+out=.*$/, "")
        return name ? src + " out=" + name : src
    }

    function openWith(text) {
        carry = ({})
        editor.text = ""
        items = []
        picks = []
        expanded = {}
        previewedText = ""
        renaming = -1
        passcode.text = ""
        dirField.text = app.setting("download/dir")
        const c = connectionChoices.indexOf(Number(app.setting("download/connections")))
        connections.currentIndex = c >= 0 ? c : connectionChoices.indexOf(16)
        queue.currentIndex = 0
        recent = recentDirs()
        open()
        if (text !== "") editor.text = app.normalizeLinks(text)
        else if (String(app.setting("general/pasteOnNew", true)) !== "false") pasteLinks(true)
        // links already in: Enter starts them; an empty box takes typing
        if (editor.text !== "") { debounce.stop(); previewNow(); startButton.forceActiveFocus() }
        else editor.textArea.forceActiveFocus()
    }
    // More links while the dialog is open (paste, drop, the clipboard toast): lines not already in the box go at the
    // end and the whole list is previewed again; files picked and folds opened on the earlier lines stay as they
    // were. Returns how many lines were added (0: all of them were in already).
    function appendLinks(text) {
        const have = lines.map(l => l.replace(/\s+out=.*$/, ""))
        const add = []
        for (const l of linkLines(app.normalizeLinks(text || ""))) {
            const src = l.replace(/\s+out=.*$/, "")
            if (have.indexOf(src) < 0) { have.push(src); add.push(l) }
        }
        if (!add.length) return 0
        if (fresh) {   // keep what the user did on the lines already previewed
            const c = {}
            lines.forEach((l, i) => { c[l] = { picks: picks[i] || null, expanded: !!expanded[i] } })
            carry = c
        }
        renaming = -1
        const base = editor.text.replace(/\s+$/, "")
        editor.text = (base === "" ? "" : base + "\n") + add.join("\n")
        debounce.stop()
        previewNow()
        startButton.forceActiveFocus()
        return add.length
    }
    property var carry: ({})            // line text -> picks / fold of a line previewed before appendLinks
    // Paste the clipboard; when onlyLinks, keep it only if every line is a link (ordinary text stays out).
    function pasteLinks(onlyLinks) {
        const before = editor.text
        editor.textArea.paste()
        // a share blob (「链接：… 提取码：…」) becomes its link
        const norm = app.normalizeLinks(editor.text)
        if (norm !== editor.text) editor.text = norm
        if (!onlyLinks) return
        const added = linkLines(editor.text)
        if (!added.length || !added.every(isLink)) editor.text = before
    }
    function linksWithCode() {
        return app.withPasscode(app.normalizeLinks(editor.text), passcode.text, lockedSources)
    }
    function applyPasscode() {
        if (passcode.text.trim() === "") return
        editor.text = linksWithCode()   // the preview runs again and checks the code
    }
    function previewNow() {
        resolving = lineCount > 0
        previewedText = editor.text
        app.preview(editor.text)
    }
    function setLine(i, line) {
        let n = -1
        editor.text = editor.text.split("\n").map(l => {
            const t = l.trim()
            if (t === "" || t[0] === "#") return l
            return ++n === i ? line : l
        }).join("\n")
    }
    function rename(i, name) {
        renaming = -1
        name = name.trim()
        if (!items[i] || name === "" || name === items[i].name) return
        const wasFresh = fresh
        setLine(i, withName(lines[i], name))
        if (!wasFresh) return
        // the preview still holds: only the name changed
        debounce.stop()
        previewedText = editor.text
        const copy = items.slice()
        copy[i] = Object.assign({}, copy[i], { name: name })
        items = copy
    }
    function toggleFile(line, index, wanted) {
        const copy = picks.slice()
        copy[line] = copy[line].map(f => f.index === index ? Object.assign({}, f, { wanted: wanted }) : f)
        picks = copy
    }
    function setExpanded(line, on) {
        const e = Object.assign({}, expanded)
        e[line] = on
        expanded = e
    }
    function recentDirs() {
        const v = app.setting("download/recentDirs", "")
        return (Array.isArray(v) ? v : String(v).split("\n")).filter(d => d !== "")
    }
    function rememberDir(dir) {
        if (!dir) return
        app.setSetting("download/recentDirs", [dir].concat(recentDirs().filter(d => d !== dir)).slice(0, 6).join("\n"))
    }

    function submit(startNow) {
        if (!keep.length) return
        const options = { maxConnections: connectionChoices[connections.currentIndex] }
        // Previewed multi-file lines go in with the files checked here (all unless unchecked), so no task stops
        // to ask; without a fresh preview the tasks take every file themselves.
        if (fresh) options.wantedByLine = keep.map(i => picks[i] ? picks[i].filter(f => f.wanted).map(f => f.index) : null)
        if (!startNow) options.startPaused = true
        const q = app.queues[queue.currentIndex]
        const ids = app.add(app.withPasscode(keep.map(i => lines[i]).join("\n"), passcode.text, lockedSources),
                            dirField.text, q ? q.name : "", options)
        rememberDir(dirField.text)
        close()
        dlg.added(ids.length, !startNow)
    }

    Connections {
        target: app
        function onPreviewReady(result) {
            dlg.resolving = false
            dlg.items = result
            const lines = dlg.linkLines(dlg.previewedText)
            const carry = dlg.carry
            dlg.carry = ({})
            dlg.picks = result.map((i, n) => {
                const files = i.files || []
                const kept = carry[lines[n]] && carry[lines[n]].picks
                if (kept && kept.length === files.length) return kept
                return files.length > 1 ? files.map(f => Object.assign({}, f, { wanted: true })) : null
            })
            // a lone multi-file link shows its files; more lines keep them folded (unless opened before)
            const e = {}
            result.forEach((i, n) => { if (carry[lines[n]] && carry[lines[n]].expanded && dlg.picks[n]) e[n] = true })
            if (result.length === 1 && dlg.picks[0]) e[0] = true
            dlg.expanded = e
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

    Shortcut {
        sequences: ["Return", "Enter"]
        enabled: dlg.visible && !editor.textArea.activeFocus && dlg.renaming < 0 && !passcode.activeFocus && !recentMenu.visible
        onActivated: dlg.onEnter()
    }
    Shortcut {
        sequences: ["Ctrl+Return", "Ctrl+Enter"]
        enabled: dlg.visible && dlg.renaming < 0 && !passcode.activeFocus && !recentMenu.visible
        onActivated: dlg.submit(true)
    }
    Shortcut { sequence: "Ctrl+Shift+Return"; enabled: dlg.visible; onActivated: dlg.submit(false) }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.space2
        Text {
            Layout.fillWidth: true
            text: qsTr("每行一个链接：http(s)、ftp、magnet、ed2k、.torrent、网盘分享（如夸克）；在链接后加空格和 out=文件名 可重命名")
            color: Theme.mutedForeground
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
        Badge {
            visible: dlg.lineCount > 0
            text: qsTr("%1 个链接").arg(dlg.lineCount)
            tone: "info"
        }
        Button {
            size: "sm"
            kind: "ghost"
            iconName: "clipboard"
            text: qsTr("粘贴")
            tip: qsTr("粘贴剪贴板里的链接")
            onClicked: {
                const t = editor.textArea
                if (t.length > 0 && !editor.text.endsWith("\n")) { t.cursorPosition = t.length; t.insert(t.length, "\n") }
                t.cursorPosition = t.length
                dlg.pasteLinks(false)
                t.forceActiveFocus()
            }
        }
    }

    CodeEditor {
        id: editor
        Layout.fillWidth: true
        Layout.preferredHeight: 96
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
            objectName: "passcodeField"
            Layout.fillWidth: true
            iconName: "key"
            placeholderText: qsTr("这个分享需要提取码")
            onAccepted: dlg.applyPasscode()
        }
        Button { text: qsTr("验证"); enabled: passcode.text.trim() !== ""; onClicked: dlg.applyPasscode() }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(previewCol.implicitHeight + Theme.space3 * 2, 360)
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
                        : !dlg.fresh ? qsTr("共 %1 个链接").arg(dlg.lineCount)
                        : dlg.totalText
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                    font.weight: Font.DemiBold
                    font.features: { "tnum": 1 }
                }
                Spinner { visible: dlg.resolving; size: 14 }
            }

            ListView {
                id: rows
                Layout.fillWidth: true
                Layout.fillHeight: true
                implicitHeight: contentHeight
                clip: true
                spacing: 2
                cacheBuffer: 4000
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                // before the preview answers, one pending row per line
                model: dlg.fresh ? dlg.items
                     : dlg.lines.map(l => ({ source: l.replace(/\s+out=.*$/, ""), name: dlg.lineName(l), size: -1, error: "",
                                             files: [], pending: true }))
                keyNavigationEnabled: true
                activeFocusOnTab: true
                currentIndex: -1
                signal renameRequested(int line)
                Keys.onPressed: e => {
                    const i = currentIndex
                    if (i < 0) return
                    if (e.key === Qt.Key_F2) { rows.renameRequested(i); e.accepted = true }
                    else if (e.key === Qt.Key_Right && dlg.fresh && dlg.picks[i]) { dlg.setExpanded(i, true); e.accepted = true }
                    else if (e.key === Qt.Key_Left && dlg.fresh && dlg.picks[i]) { dlg.setExpanded(i, false); e.accepted = true }
                }
                delegate: ColumnLayout {
                    id: row
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    spacing: Theme.space1
                    readonly property bool open: !!files && !!dlg.expanded[index]
                    readonly property int wantedCount: files ? files.filter(f => f.wanted).length : 0
                    readonly property bool skipped: !!files && wantedCount === 0
                    readonly property bool pending: !!modelData.pending
                    readonly property var files: pending ? null : dlg.picks[index] || null
                    readonly property bool canRename: !pending && !files && !modelData.error
                    Connections { target: rows; function onRenameRequested(line) { if (line === row.index) row.beginRename() } }
                    function beginRename() {
                        if (!canRename) return
                        dlg.renaming = index
                        renamer.begin(modelData.name, true)
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 34
                        HoverHandler { id: rowHover }
                        Rectangle {
                            anchors.fill: parent
                            radius: Theme.radiusSm
                            readonly property bool current: row.ListView.isCurrentItem && rows.activeFocus
                            visible: current || rowHover.hovered
                            color: current ? Theme.brandSoft : Theme.hover
                        }
                        TapHandler {
                            onTapped: { rows.currentIndex = row.index; if (row.files) dlg.setExpanded(row.index, !row.open) }
                            onDoubleTapped: row.beginRename()
                        }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.space2
                            anchors.rightMargin: Theme.space1
                            spacing: Theme.space2
                            Icon {
                                visible: !!row.files
                                name: row.open ? "chevron-down" : "chevron-right"
                                size: 14
                                color: Theme.textFaint
                            }
                            Icon {
                                name: row.modelData.error ? "circle-alert"
                                    : row.files ? "folder"
                                    : row.modelData.source.indexOf("magnet:") === 0 ? "magnet" : Fmt.fileIcon(row.modelData.name)
                                size: 16
                                color: row.modelData.error ? Theme.destructive : row.files ? Theme.brand : Theme.mutedForeground
                            }
                            Item {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Text {
                                    anchors.fill: parent
                                    verticalAlignment: Text.AlignVCenter
                                    visible: !renamer.open
                                    text: row.modelData.name
                                    color: row.skipped ? Theme.textFaint : Theme.foreground
                                    font.pixelSize: Theme.fontSmall
                                    font.strikeout: row.skipped
                                    elide: Text.ElideMiddle
                                }
                                InlineRename {
                                    id: renamer
                                    anchors.fill: parent
                                    anchors.topMargin: 3
                                    anchors.bottomMargin: 3
                                    onCommitted: t => dlg.rename(row.index, t)
                                    onCanceled: { dlg.renaming = -1; rows.forceActiveFocus() }
                                }
                            }
                            IconButton {
                                visible: row.canRename && (rowHover.hovered || row.ListView.isCurrentItem) && !renamer.open
                                iconName: "pencil"
                                size: 24
                                iconSize: 13
                                tip: qsTr("重命名（F2）")
                                onClicked: row.beginRename()
                            }
                            Spinner { visible: row.pending && dlg.resolving; size: 12 }
                            Text {
                                objectName: "status"
                                text: dlg.statusOf(row.index)
                                color: row.modelData.error ? Theme.destructive : row.pending ? Theme.textFaint : Theme.mutedForeground
                                font.pixelSize: Theme.fontSmall
                                font.features: { "tnum": 1 }
                                Layout.maximumWidth: 260
                                elide: Text.ElideRight
                            }
                        }
                    }
                    FileSelectList {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.space5
                        Layout.preferredHeight: Math.min(300, 96 + (row.files ? row.files.length : 0) * 30)
                        visible: row.open
                        files: row.files || []
                        onToggled: (index, wanted) => dlg.toggleFile(row.index, index, wanted)
                    }
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.space2
        TextField {
            id: dirField
            Layout.fillWidth: true
            iconName: "folder"
            placeholderText: qsTr("保存到")
            IconButton {
                id: recentButton
                visible: dlg.recent.length > 0
                iconName: "clock"
                size: 24
                iconSize: 14
                tip: qsTr("最近的文件夹")
                onClicked: {
                    recentMenu.model = dlg.recent.map(d => ({ id: d, text: d, icon: "folder", checkable: true, checked: d === dirField.text }))
                    recentMenu.popup(recentButton, 0, recentButton.height)
                }
            }
        }
        Button { objectName: "browseButton"; text: qsTr("浏览…"); iconName: "folder-open"
                 onClicked: picker.chooseFolder(qsTr("选择保存目录"), dirField.text, p => { if (p) dirField.text = p }) }
    }
    Menu { id: recentMenu; onTriggered: id => dirField.text = id }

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

    buttons: [
        Button { objectName: "torrentButton"; text: qsTr("打开种子…"); iconName: "magnet"
                 onClicked: picker.openFiles(qsTr("打开种子文件"), "", [{ name: qsTr("种子文件"), patterns: ["*.torrent"] }],
                                             true, p => { if (p) dlg.appendLinks(p) }) },
        Button { objectName: "cancelButton"; text: qsTr("取消"); onClicked: dlg.close() },
        Button {
            objectName: "laterButton"
            iconName: "pause"
            text: qsTr("稍后下载")
            tip: qsTr("添加后先暂停（Ctrl+Shift+Enter）")
            enabled: dlg.keep.length > 0
            onClicked: dlg.submit(false)
        },
        Button {
            id: startButton
            objectName: "startButton"
            kind: "primary"
            iconName: "download"
            text: dlg.startText
            tip: qsTr("Enter；在链接框里按 Ctrl+Enter")
            enabled: dlg.keep.length > 0
            onClicked: dlg.submit(true)
        }
    ]
}
