// HX-IDM main window on HxUi's modern shell: the Sidebar (glass, vibrancy under a translucent theme), pages in a
// PageHost (crossfade + rise, pages made off the click and kept alive), the title bar's crumbs, a Ctrl+K command
// palette, the new-download dialog, a drop target over the whole window, completion notices, and the hooks the
// --screenshot-dir run drives (shotList / prepareShot / finishShot).
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

AppWindow {
    id: win
    width: 1280
    height: 820
    minimumWidth: 960
    minimumHeight: 620
    titleCrumbs: [qsTr("HX-IDM"), view === "tasks" ? filterTitle(filter) : ({ browser: qsTr("浏览器"), rss: qsTr("RSS 订阅"), plugins: qsTr("插件"),
                                                                           settings: qsTr("设置") })[view]]
    titleSize: Theme.fontSmall
    commandPalette: palette

    property bool shooting: false
    property bool trayAvailable: false
    property string startTheme: ""
    // the pages, made by the PageHost on first visit; ShotScript and the shortcuts reach them through these
    property Item tasksPage: null
    property Item settingsPage: null

    // view: tasks | browser | rss | plugins | settings; filter applies to the tasks view
    property string view: "tasks"
    property string filter: "all"
    readonly property var counts: app.tasks.counts

    function go(v, f) {
        view = v
        if (f !== undefined) {
            filter = f
            app.filtered.filter = f
        }
    }
    // An open new-download dialog is never wiped: more links (paste, drop, the clipboard toast) join its list
    function newDownload(text) {
        const t = text || ""
        if (!newDialog.visible) { newDialog.openWith(t); return }
        if (t === "") return
        const n = newDialog.appendLinks(t)
        win.toast(n > 0 ? qsTr("已加入 %1 个链接").arg(n) : qsTr("这些链接已在新建下载窗口里"), "info")
    }
    // Ctrl+V on the task page: the clipboard's text goes straight into the new-download dialog
    function pasteLinks() {
        clip.text = ""
        clip.paste()
        const text = clip.text.trim()
        if (text) newDownload(text)
        else win.toast(qsTr("剪贴板里没有链接"), "info")
    }
    function showView(v) { go(v) }   // the tray's 设置
    // a theme change (mode, skin, preset) with Theme.restyling on: every colour Behavior lands at once instead of
    // hundreds of colour animations starting together over every page the PageHost keeps
    function restyle(change) {
        Theme.restyling = true
        try { change() } finally { Theme.restyling = false }
    }
    function filterTitle(f) {
        const names = { all: qsTr("全部任务"), downloading: qsTr("下载中"), completed: qsTr("已完成"),
                        paused: qsTr("已暂停"), failed: qsTr("已出错"), selecting: qsTr("待选择"), "cat:video": qsTr("视频"), "cat:audio": qsTr("音频"),
                        "cat:document": qsTr("文档"), "cat:archive": qsTr("压缩包"), "cat:program": qsTr("程序"),
                        "cat:torrent": qsTr("种子") }
        if (names[f]) return names[f]
        if (f.indexOf("queue:") === 0) return qsTr("队列 · %1").arg(Fmt.queueTitle(f.slice(6)))
        return f
    }

    Component.onCompleted: {
        // the look (preset, material, radius, density, motion) is HxThemeEngine's, kept in QSettings; a screenshot
        // run keeps the default look and writes nothing
        if (!shooting) Theme.engine.persistent = true
        Theme.mode = startTheme !== "" ? startTheme : app.setting("appearance/theme")
        Theme.skin = app.setting("appearance/skin", "default")
    }

    Connections {
        target: app
        function onSettingChanged(key, value) {
            if (key === "appearance/theme") win.restyle(() => Theme.mode = value)
        }
        function onClipboardLink(text) {
            win.toast(qsTr("剪贴板里有链接"), "info", 6000, qsTr("下载"), () => win.newDownload(text))
        }
        function onActionSuggested(id, action) { taskActions.openFor(id, action) }
        function onTaskActionDone(id, actionId, ok, message) { win.toast(message, ok ? "success" : "error") }
        function onTaskFinished(name, ok, message) {
            // the ini store gives booleans back as "true" / "false" strings
            if (String(app.setting("general/notifyOnComplete", true)) === "false") return
            win.finished.push({ name: name, ok: ok, message: message })
            if (!finishedFlush.running) finishedFlush.start()
        }
    }

    // Completion notices: what finished within 600 ms is one card, and while a card is still up the next ones join
    // it (a burst of browser handoffs finishing is one card that counts up, not a card per file)
    property var finished: []
    property string finishedKey: ""
    property int finishedOk: 0
    property int finishedFailed: 0
    property string finishedLast: ""
    Timer { id: finishedFlush; interval: 600; onTriggered: win.flushFinished() }
    function flushFinished() {
        const batch = finished
        finished = []
        if (batch.length === 0) return
        const live = finishedKey !== "" && notices.stateOf(finishedKey) !== ""
        if (!live && batch.length === 1) {
            const f = batch[0]
            finishedOk = f.ok ? 1 : 0
            finishedFailed = f.ok ? 0 : 1
            finishedLast = f.name
            finishedKey = notices.post({ title: f.ok ? qsTr("下载完成") : qsTr("下载失败"), text: f.ok ? f.name : f.name + "\n" + f.message,
                                         icon: f.ok ? "circle-check" : "circle-alert", tone: f.ok ? "success" : "danger",
                                         timeoutMs: 6000, handoff: false })
            return
        }
        if (!live) { finishedOk = 0; finishedFailed = 0 }
        for (const f of batch) {
            if (f.ok) ++finishedOk; else ++finishedFailed
            finishedLast = f.name
        }
        const title = finishedFailed === 0 ? qsTr("%1 个下载完成").arg(finishedOk)
                    : finishedOk === 0 ? qsTr("%1 个下载失败").arg(finishedFailed)
                    : qsTr("%1 个完成，%2 个失败").arg(finishedOk).arg(finishedFailed)
        const card = { title: title, text: qsTr("最后一个：%1").arg(finishedLast),
                       icon: finishedFailed === 0 ? "circle-check" : "circle-alert",
                       tone: finishedFailed === 0 ? "success" : "warning", timeoutMs: 6000, handoff: false }
        if (!live || !notices.update(finishedKey, card)) finishedKey = notices.post(card)
    }

    NoticeHost { id: notices; corner: "bottom-right" }
    Instantiator { // a Window under an Item would be embedded in this window
        active: !win.shooting
        delegate: NoticeWindow { host: notices }
    }

    sidebar: Sidebar {
        id: sidebar
        appName: "HX-IDM"
        appVersion: build.short   // "v0.2.0 · r123": project(VERSION) + git, src/app/BuildInfo.h
        // the app icon (packaging/icons, bundled as :/icons/hx-idm-<size>.png) at the size closest above 36 px * DPR
        appIcon: "qrc:/icons/hx-idm-" + ([48, 64, 128, 256, 512].find(s => s >= 36 * Screen.devicePixelRatio) || 512) + ".png"
        appIconRound: false   // the icon is already a rounded square
        paletteIcon: "search"

        SidebarSection { text: qsTr("下载") }
        SidebarItem { text: qsTr("全部"); iconName: "layers"; count: win.counts.all || 0
                      selected: win.view === "tasks" && win.filter === "all"; onClicked: win.go("tasks", "all") }
        SidebarItem { text: qsTr("下载中"); iconName: "download"; count: win.counts.downloading || 0
                      selected: win.view === "tasks" && win.filter === "downloading"; onClicked: win.go("tasks", "downloading") }
        SidebarItem { text: qsTr("已完成"); iconName: "circle-check"; count: win.counts.completed || 0
                      selected: win.view === "tasks" && win.filter === "completed"; onClicked: win.go("tasks", "completed") }
        SidebarItem { text: qsTr("已暂停"); iconName: "pause"; count: win.counts.paused || 0
                      selected: win.view === "tasks" && win.filter === "paused"; onClicked: win.go("tasks", "paused") }
        SidebarItem { text: qsTr("已出错"); iconName: "circle-alert"; count: win.counts.failed || 0
                      selected: win.view === "tasks" && win.filter === "failed"; onClicked: win.go("tasks", "failed") }
        // only when a task really waits on a choice (the default is to download every file)
        SidebarItem { text: qsTr("待选择"); iconName: "list-tree"; count: win.counts.selecting || 0
                      visible: (win.counts.selecting || 0) > 0 || win.filter === "selecting"
                      selected: win.view === "tasks" && win.filter === "selecting"; onClicked: win.go("tasks", "selecting") }

        SidebarSection { text: qsTr("队列") }
        Repeater {
            model: app.queues
            SidebarItem {
                required property var modelData
                readonly property string key: "queue:" + modelData.name
                text: Fmt.queueTitle(modelData.name)
                iconName: modelData.startCron ? "clock" : "list"
                count: win.counts[key] || 0
                selected: win.view === "tasks" && win.filter === key
                onClicked: win.go("tasks", key)
            }
        }

        // 工具 above 分类: on a short window the rarely used categories are what scrolls under the speed card
        SidebarSection { text: qsTr("工具") }
        SidebarItem { text: qsTr("浏览器"); iconName: "globe"; selected: win.view === "browser"; onClicked: win.go("browser") }
        SidebarItem { text: qsTr("RSS 订阅"); iconName: "radar"; selected: win.view === "rss"; onClicked: win.go("rss") }
        SidebarItem { text: qsTr("插件"); iconName: "plug"; count: app.plugins.count
                      selected: win.view === "plugins"; onClicked: win.go("plugins") }

        SidebarSection { text: qsTr("分类") }
        Repeater {
            model: [{ key: "cat:video", text: qsTr("视频"), icon: "film" },
                    { key: "cat:audio", text: qsTr("音频"), icon: "music" },
                    { key: "cat:document", text: qsTr("文档"), icon: "file-text" },
                    { key: "cat:archive", text: qsTr("压缩包"), icon: "file-archive" },
                    { key: "cat:program", text: qsTr("程序"), icon: "package" },
                    { key: "cat:torrent", text: qsTr("种子"), icon: "magnet" }]
            SidebarItem {
                required property var modelData
                text: modelData.text
                iconName: modelData.icon
                count: win.counts[modelData.key] || 0
                // an empty category only takes room from the list above it
                visible: count > 0 || selected
                selected: win.view === "tasks" && win.filter === modelData.key
                onClicked: win.go("tasks", modelData.key)
            }
        }

        footer: [
            SpeedCard { Layout.fillWidth: true },
            SidebarItem { text: qsTr("设置"); iconName: "settings"; selected: win.view === "settings"; onClicked: win.go("settings") }
        ]
    }

    // the pages: keyed, made asynchronously off the click and kept alive (cacheSize covers all five, so the task
    // list, its selection and scroll survive a visit to 设置). A screenshot run makes them synchronously.
    PageHost {
        id: pages
        anchors.fill: parent
        current: win.view
        order: ["tasks", "browser", "rss", "plugins", "settings"]
        cacheSize: 5
        asynchronous: !win.shooting
        pages: ({ tasks: tasksComp, browser: browserComp, rss: rssComp, plugins: pluginsComp, settings: settingsComp })
    }
    Component {
        id: tasksComp
        TasksPage {
            title: win.filterTitle(win.filter)
            onNewRequested: win.newDownload("")
            onFilterRequested: f => win.go("tasks", f)
            onToast: (text, kind) => win.toast(text, kind)
            id: tp
            Component.onCompleted: win.tasksPage = tp
        }
    }
    Component { id: browserComp; BrowserPage {} }
    Component { id: rssComp; RssPage { onNewRequested: win.newDownload("") } }
    Component {
        id: pluginsComp
        Page {
            title: qsTr("插件")
            subtitle: qsTr("解析器、加速器和钩子；关掉的插件不参与新任务")
            PluginsPanel { Layout.fillWidth: true }
        }
    }
    Component { id: settingsComp; SettingsView { id: sv; Component.onCompleted: win.settingsPage = sv } }

    // Ctrl+K (and the sidebar's search button): pages, filters, queues and the everyday commands
    CommandPalette {
        id: palette
        placeholderText: qsTr("搜索页面、分类和命令…")
        model: {
            const f = (key, icon) => ({ group: qsTr("任务"), title: win.filterTitle(key), icon: icon, keywords: key,
                                        action: () => win.go("tasks", key) })
            const out = [f("all", "layers"), f("downloading", "download"), f("completed", "circle-check"),
                         f("paused", "pause"), f("failed", "circle-alert"),
                         f("cat:video", "film"), f("cat:audio", "music"), f("cat:document", "file-text"),
                         f("cat:archive", "file-archive"), f("cat:program", "package"), f("cat:torrent", "magnet")]
            app.queues.forEach(q => out.push({ group: qsTr("队列"), title: Fmt.queueTitle(q.name), icon: q.startCron ? "clock" : "list",
                                               keywords: "queue " + q.name, action: () => win.go("tasks", "queue:" + q.name) }))
            out.push({ group: qsTr("页面"), title: qsTr("浏览器"), icon: "globe", keywords: "browser firefox tabs 浏览器 标签页", action: () => win.go("browser") })
            out.push({ group: qsTr("页面"), title: qsTr("RSS 订阅"), icon: "radar", keywords: "rss feed", action: () => win.go("rss") })
            out.push({ group: qsTr("页面"), title: qsTr("插件"), icon: "plug", keywords: "plugin", action: () => win.go("plugins") })
            out.push({ group: qsTr("页面"), title: qsTr("设置"), icon: "settings", keywords: "settings 设置", action: () => win.go("settings") })
            out.push({ group: qsTr("命令"), title: qsTr("新建下载"), icon: "plus", shortcut: "Ctrl+N", keywords: "new download 新建 添加",
                       action: () => win.newDownload("") })
            out.push({ group: qsTr("命令"), title: qsTr("粘贴链接"), icon: "clipboard-paste", shortcut: "Ctrl+V", keywords: "paste 剪贴板",
                       action: () => { win.go("tasks"); win.pasteLinks() } })
            out.push({ group: qsTr("命令"), title: Theme.dark ? qsTr("切换到浅色") : qsTr("切换到深色"), icon: Theme.dark ? "sun" : "moon",
                       keywords: "theme dark light 主题", action: () => app.setSetting("appearance/theme", Theme.dark ? "light" : "dark") })
            return out
        }
    }

    DropOverlay {
        id: drop
        anchors.fill: parent
        onLinksDropped: text => win.newDownload(text)
    }

    NewDownloadDialog {
        id: newDialog
        onAdded: (n, paused) => win.toast(paused ? qsTr("已添加 %1 个任务（已暂停）").arg(n)
                                                 : qsTr("已添加 %1 个任务").arg(n), "success")
    }

    TaskActionDialog { id: taskActions }

    Shortcut { sequence: "Ctrl+N"; enabled: !newDialog.visible; onActivated: win.newDownload("") }
    // a focused text field takes Ctrl+V first, so this only fires over the list
    Shortcut {
        sequence: StandardKey.Paste
        enabled: win.view === "tasks" && !newDialog.visible
        onActivated: win.pasteLinks()
    }
    TextEdit { id: clip; visible: false }

    // ---- screenshot run ----
    ShotScript { id: shots; window: win; tasksPage: win.tasksPage; settingsPage: win.settingsPage; newDialog: newDialog; drop: drop }
    function shotList() { return shots.list() }
    function prepareShot(shot) { shots.prepare(shot) }
    function finishShot(shot) { shots.finish(shot) }
}
