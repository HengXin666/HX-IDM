// HX-IDM main window: sidebar navigation, the task page, RSS / plugins / settings, the new-download dialog,
// a drop target over the whole window, completion notices, and the hooks the --screenshot-dir run drives
// (shotList / prepareShot / finishShot).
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
    titleText: qsTr("HX-IDM")

    property bool shooting: false
    property bool trayAvailable: false
    property string startTheme: ""

    // view: tasks | rss | plugins | settings; filter applies to the tasks view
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
    function newDownload(text) { newDialog.openWith(text || "") }
    function showView(v) { go(v) }   // the tray's 设置
    function filterTitle(f) {
        const names = { all: qsTr("全部任务"), downloading: qsTr("下载中"), completed: qsTr("已完成"),
                        paused: qsTr("已暂停"), "cat:video": qsTr("视频"), "cat:audio": qsTr("音频"),
                        "cat:document": qsTr("文档"), "cat:archive": qsTr("压缩包"), "cat:program": qsTr("程序"),
                        "cat:torrent": qsTr("种子") }
        if (names[f]) return names[f]
        if (f.indexOf("queue:") === 0) return qsTr("队列 · %1").arg(Fmt.queueTitle(f.slice(6)))
        return f
    }

    Component.onCompleted: {
        Theme.mode = startTheme !== "" ? startTheme : app.setting("appearance/theme")
        Theme.skin = app.setting("appearance/skin", "default")
    }

    Connections {
        target: app
        function onSettingChanged(key, value) {
            if (key === "appearance/theme") Theme.mode = value
        }
        function onClipboardLink(text) {
            win.toast(qsTr("剪贴板里有链接"), "info", 6000, qsTr("下载"), () => win.newDownload(text))
        }
        function onActionSuggested(id, action) { taskActions.openFor(id, action) }
        function onTaskActionDone(id, actionId, ok, message) { win.toast(message, ok ? "success" : "error") }
        function onTaskFinished(name, ok, message) {
            if (!app.setting("general/notifyOnComplete")) return
            notices.post({ title: ok ? qsTr("下载完成") : qsTr("下载失败"), text: ok ? name : name + "\n" + message,
                           icon: ok ? "circle-check" : "circle-alert", tone: ok ? "success" : "danger",
                           timeoutMs: 6000, handoff: false })
        }
    }

    NoticeHost { id: notices; corner: "bottom-right" }
    Instantiator { // a Window under an Item would be embedded in this window
        active: !win.shooting
        delegate: NoticeWindow { host: notices }
    }

    sidebar: Sidebar {
        appName: "HX-IDM"
        appVersion: "v" + Qt.application.version

        SidebarSection { text: qsTr("下载") }
        SidebarItem { text: qsTr("全部"); iconName: "layers"; count: win.counts.all || 0
                      selected: win.view === "tasks" && win.filter === "all"; onClicked: win.go("tasks", "all") }
        SidebarItem { text: qsTr("下载中"); iconName: "download"; count: win.counts.downloading || 0
                      selected: win.view === "tasks" && win.filter === "downloading"; onClicked: win.go("tasks", "downloading") }
        SidebarItem { text: qsTr("已完成"); iconName: "circle-check"; count: win.counts.completed || 0
                      selected: win.view === "tasks" && win.filter === "completed"; onClicked: win.go("tasks", "completed") }
        SidebarItem { text: qsTr("已暂停"); iconName: "pause"; count: win.counts.paused || 0
                      selected: win.view === "tasks" && win.filter === "paused"; onClicked: win.go("tasks", "paused") }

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
                selected: win.view === "tasks" && win.filter === modelData.key
                onClicked: win.go("tasks", modelData.key)
            }
        }

        SidebarSection { text: qsTr("更多") }
        SidebarItem { text: qsTr("RSS 订阅"); iconName: "radar"; selected: win.view === "rss"; onClicked: win.go("rss") }
        SidebarItem { text: qsTr("插件"); iconName: "plug"; count: app.plugins.count
                      selected: win.view === "plugins"; onClicked: win.go("plugins") }

        footer: [
            SpeedCard { Layout.fillWidth: true },
            SidebarItem { text: qsTr("设置"); iconName: "settings"; selected: win.view === "settings"; onClicked: win.go("settings") }
        ]
    }

    StackLayout {
        anchors.fill: parent
        clip: true
        currentIndex: ["tasks", "rss", "plugins", "settings"].indexOf(win.view)
        TasksPage {
            id: tasksPage
            title: win.filterTitle(win.filter)
            onNewRequested: win.newDownload("")
            onToast: (text, kind) => win.toast(text, kind)
        }
        RssPage { onNewRequested: win.newDownload("") }
        Page {
            title: qsTr("插件")
            subtitle: qsTr("解析器、加速器和钩子; 关掉的插件不参与新任务")
            PluginsPanel { Layout.fillWidth: true }
        }
        SettingsPage { id: settingsPage }
    }

    DropOverlay {
        id: drop
        anchors.fill: parent
        onLinksDropped: text => win.newDownload(text)
    }

    NewDownloadDialog {
        id: newDialog
        onAdded: n => win.toast(qsTr("已添加 %1 个任务").arg(n), "success")
    }

    TaskActionDialog { id: taskActions }

    Shortcut { sequence: "Ctrl+N"; onActivated: win.newDownload("") }

    // ---- screenshot run ----
    ShotScript { id: shots; window: win; tasksPage: tasksPage; settingsPage: settingsPage; newDialog: newDialog; drop: drop }
    function shotList() { return shots.list() }
    function prepareShot(shot) { shots.prepare(shot) }
    function finishShot(shot) { shots.finish(shot) }
}
