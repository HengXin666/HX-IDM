// ShotScript: the pages and dialogs the --screenshot-dir run captures, in dark and light, and how to stage each.
import QtQuick
import HxUi

QtObject {
    id: script
    property var window
    property var tasksPage
    property var settingsPage
    property var newDialog
    property var drop

    readonly property var shots: [
        { file: "tasks", task: "ubuntu-24.04.1-desktop-amd64.iso", tab: 0 },
        { file: "tasks-segments", task: "ubuntu-24.04.1-desktop-amd64.iso", tab: 1 },
        { file: "tasks-bt-pieces", task: "Big Buck Bunny 2008 1080p", tab: 1 },
        { file: "tasks-bt-files", task: "Big Buck Bunny 2008 1080p", tab: 2 },
        { file: "tasks-bt-peers", task: "Big Buck Bunny 2008 1080p", tab: 3 },
        { file: "tasks-hls", task: "直播回放 第05话.mp4", tab: 0 },
        { file: "tasks-failed", task: "dataset-2026.tar.zst", tab: 0 },
        { file: "tasks-log", task: "dataset-2026.tar.zst", tab: 4 },
        { file: "tasks-grouped", task: "Frieren.S01E28.1080p.WEB-DL.mkv", tab: 1, group: true },
        { file: "tasks-menu", task: "ubuntu-24.04.1-desktop-amd64.iso", tab: 0, menu: true, wait: 600 },
        { file: "tasks-multiselect", task: "ubuntu-24.04.1-desktop-amd64.iso", tab: 0, multi: true },
        { file: "filter-downloading", filter: "downloading", task: "Frieren.S01E28.1080p.WEB-DL.mkv", tab: 0 },
        { file: "filter-video", filter: "cat:video", task: "直播回放 第05话.mp4", tab: 1 },
        { file: "filter-queue-night", filter: "queue:夜间", task: "node-v22.12.0-linux-x64.tar.xz", tab: 0 },
        { file: "search-empty", search: "没有这个任务" },
        { file: "dialog-new-batch", dialog: "new", wait: 900,
          text: "https://releases.ubuntu.com/24.04.1/ubuntu-24.04.1-live-server-amd64.iso\n"
                + "https://download.blender.org/release/Blender4.3/blender-4.3.2-linux-x64.tar.xz\n"
                + "https://example.com/report.pdf out=季度报告.pdf" },
        { file: "dialog-new-torrent", dialog: "new", wait: 900,
          text: "magnet:?xt=urn:btih:08ada5a7a6183aae1e09d831df6748d566095a10&dn=Sintel.2010.1080p" },
        { file: "dialog-new-netdisk", dialog: "new", wait: 900, text: "https://pan.example.com/s/1AbCdEf?pwd=x9k2" },
        { file: "dialog-new-multi", dialog: "new", wait: 900,
          text: "magnet:?xt=urn:btih:08ada5a7a6183aae1e09d831df6748d566095a10&dn=Sintel.2010.1080p\n"
                + "magnet:?xt=urn:btih:dd8255ecdc7ca55fb0bbf81323d87062db1f6d1c&dn=Big.Buck.Bunny.2008\n"
                + "magnet:?xt=urn:btih:c9e15763f722f23e98a29decdfae341b98d53056&dn=Cosmos.Laundromat.2015" },
        { file: "dialog-select-files", task: "debian-12.8.0-amd64-DVD", dialog: "select" },
        { file: "dialog-remove", task: "qt-everywhere-src-6.8.2.tar.xz", dialog: "remove" },
        { file: "dialog-mirror", task: "ubuntu-24.04.1-desktop-amd64.iso", dialog: "mirror" },
        { file: "dialog-export", task: "ubuntu-24.04.1-desktop-amd64.iso", dialog: "export" },
        { file: "settings-general", view: "settings", section: 0 },
        { file: "settings-download", view: "settings", section: 1 },
        { file: "settings-bt", view: "settings", section: 2 },
        { file: "settings-queues", view: "settings", section: 3 },
        { file: "settings-api", view: "settings", section: 4 },
        { file: "settings-plugins", view: "settings", section: 5 },
        { file: "settings-appearance", view: "settings", section: 6 },
        { file: "plugins", view: "plugins" },
        { file: "rss", view: "rss" },
        { file: "drop-overlay", drop: true }
    ]

    function list() {
        const out = []
        for (const theme of ["dark", "light"])
            shots.forEach((s, i) => out.push(Object.assign({}, s, {
                theme: theme, file: theme + "-" + String(i + 1).padStart(2, "0") + "-" + s.file })))
        return out
    }

    function prepare(shot) {
        Theme.mode = shot.theme
        window.go(shot.view || "tasks", shot.filter || "all")
        app.filtered.groupBySeries = !!shot.group
        tasksPage.searchText = shot.search || ""
        tasksPage.selectedIds = []
        tasksPage.currentId = 0
        if (shot.section !== undefined) settingsPage.section = shot.section
        if (shot.task) {
            tasksPage.selectByName(shot.task)
            tasksPage.detailsTab = shot.tab || 0
        }
        if (shot.multi)
            tasksPage.selectedIds = [app.tasks.idOfName("ubuntu-24.04.1-desktop-amd64.iso"),
                                     app.tasks.idOfName("Big Buck Bunny 2008 1080p"),
                                     app.tasks.idOfName("直播回放 第05话.mp4")]
        if (shot.menu) tasksPage.openMenu(420, 40)
        if (shot.dialog === "new") window.newDownload(shot.text)
        else if (shot.dialog) tasksPage.runAction(shot.dialog, [tasksPage.currentId])
        drop.forced = !!shot.drop
    }

    function finish(shot) {
        tasksPage.closeOverlays()
        newDialog.close()
        drop.forced = false
        window.clearToasts()
    }
}
