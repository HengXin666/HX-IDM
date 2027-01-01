// TasksPage: toolbar, the filtered task list (multi-select, context menu, series sections) and the details
// pane of the current task under it.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Page {
    id: page
    scrollable: false
    subtitle: qsTr("%1 个任务").arg(app.filtered.count)

    signal newRequested()
    signal toast(string text, string kind)

    property var selectedIds: []
    property var currentId: 0
    property int anchorRow: -1
    property alias detailsTab: details.tab
    property alias list: listView
    property real split: 0.5
    property alias searchText: search.text

    function closeOverlays() {
        menu.close(); removeDialog.close(); mirrorDialog.close(); exportDialog.close(); selectDialog.close()
    }

    function isSelected(id) { return selectedIds.indexOf(id) >= 0 }
    function selectOnly(id, row) { selectedIds = [id]; currentId = id; anchorRow = row }
    function clickRow(id, row, modifiers) {
        if (modifiers & Qt.ControlModifier) {
            const s = selectedIds.slice()
            const at = s.indexOf(id)
            if (at >= 0) s.splice(at, 1); else s.push(id)
            selectedIds = s
            currentId = id
            anchorRow = row
        } else if ((modifiers & Qt.ShiftModifier) && anchorRow >= 0) {
            const rows = []
            for (let r = Math.min(anchorRow, row); r <= Math.max(anchorRow, row); ++r) rows.push(r)
            selectedIds = app.filtered.idsOfRows(rows)
            currentId = id
        } else {
            selectOnly(id, row)
        }
    }
    function targetIds() { return selectedIds.length ? selectedIds : (currentId ? [currentId] : []) }
    function selectByName(name) {
        const id = app.tasks.idOfName(name)
        if (id) selectOnly(id, app.filtered.rowOfId(id))
        listView.positionViewAtIndex(Math.max(0, app.filtered.rowOfId(id)), ListView.Contain)
    }
    function runAction(id, ids) {
        switch (id) {
        case "pause": app.pause(ids); break
        case "resume": app.resume(ids); break
        case "remove": removeDialog.ask(ids); break
        case "folder": app.openFolder(ids[0]); break
        case "copy": app.copyLinks(ids); page.toast(qsTr("已复制 %1 个链接").arg(ids.length), "success"); break
        case "mirror": mirrorDialog.ask(ids); break
        case "export": exportDialog.ask(ids); break
        case "select": selectDialog.openFor(ids[0]); break
        default:
            if (String(id).indexOf("queue:") === 0) {
                app.moveToQueue(ids, String(id).slice(6))
                page.toast(qsTr("已移到队列 %1").arg(Fmt.queueTitle(String(id).slice(6))), "success")
            }
        }
    }
    function openMenu(x, y) {
        const ids = targetIds()
        if (!ids.length) return
        const t = app.tasks.get(currentId)
        const queues = app.queues.map(q => ({ id: "queue:" + q.name, text: Fmt.queueTitle(q.name),
                                              checkable: true, checked: t.queue === q.name }))
        const running = ["downloading", "queued", "resolving", "seeding"].indexOf(t.state) >= 0
        const items = []
        if (t.state === "selecting") items.push({ id: "select", text: qsTr("选择文件…"), icon: "list-tree" })
        items.push(running ? { id: "pause", text: qsTr("暂停"), icon: "pause" }
                           : { id: "resume", text: t.state === "failed" ? qsTr("重试") : qsTr("继续"), icon: "play",
                               enabled: t.state !== "completed" })
        items.push({ id: "folder", text: qsTr("打开文件夹"), icon: "folder-open" },
                   { id: "copy", text: qsTr("复制链接"), icon: "copy", shortcut: "Ctrl+C" },
                   { separator: true },
                   { id: "mirror", text: t.engine === "bt" ? qsTr("添加 web seed…") : qsTr("添加镜像…"), icon: "link" },
                   { text: qsTr("移动到队列"), icon: "list", children: queues },
                   { id: "export", text: qsTr("导出 TXT…"), icon: "file-down" },
                   { separator: true },
                   { id: "remove", text: ids.length > 1 ? qsTr("删除 %1 个任务").arg(ids.length) : qsTr("删除"),
                     icon: "trash", danger: true, shortcut: "Del" })
        menu.menuIds = ids
        menu.model = items
        menu.popup(listView, x, y)
    }

    actions: [
        Button { kind: "primary"; iconName: "plus"; text: qsTr("新建"); onClicked: page.newRequested() },
        Button { iconName: "play"; text: qsTr("全部开始"); onClicked: app.startAll() },
        Button { iconName: "pause"; text: qsTr("全部暂停"); onClicked: app.pauseAll() }
    ]

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.space2
        SearchField {
            id: search
            Layout.preferredWidth: 280
            placeholderText: qsTr("搜索名称或链接")
            onTextChanged: app.filtered.search = text
        }
        IconButton {
            iconName: "layers"
            active: app.filtered.groupBySeries
            tip: active ? qsTr("取消按剧集分组") : qsTr("按剧集分组")
            onClicked: app.setSetting("ui/groupBySeries", !app.filtered.groupBySeries)
        }
        Item { Layout.fillWidth: true }
        Text {
            visible: page.selectedIds.length > 1
            text: qsTr("已选 %1 项").arg(page.selectedIds.length)
            color: Theme.mutedForeground
            font.pixelSize: Theme.fontSmall
        }
        IconButton { iconName: "play"; tip: qsTr("继续所选"); enabled: page.targetIds().length > 0
                     onClicked: app.resume(page.targetIds()) }
        IconButton { iconName: "pause"; tip: qsTr("暂停所选"); enabled: page.targetIds().length > 0
                     onClicked: app.pause(page.targetIds()) }
        IconButton { iconName: "file-down"; tip: qsTr("导出所选为 TXT"); enabled: app.filtered.count > 0
                     onClicked: exportDialog.ask(page.selectedIds.length ? page.selectedIds : app.filtered.allIds()) }
        IconButton { iconName: "trash"; kind: "danger"; tip: qsTr("删除所选"); enabled: page.targetIds().length > 0
                     onClicked: removeDialog.ask(page.targetIds()) }
    }

    SplitPane {
        Layout.fillWidth: true
        Layout.fillHeight: true
        orientation: Qt.Vertical
        ratio: page.split
        onRatioEdited: r => page.split = r
        firstMinimum: 160
        secondMinimum: 200

        Item {
            ListView {
                id: listView
                anchors.fill: parent
                clip: true
                model: app.filtered
                spacing: 2
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                section.property: app.filtered.groupBySeries ? "series" : ""
                section.delegate: Text {
                    required property string section
                    width: ListView.view.width
                    height: section !== "" ? 30 : 12
                    verticalAlignment: Text.AlignBottom
                    bottomPadding: Theme.space1
                    leftPadding: Theme.space2
                    text: section !== "" ? section : ""
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                    font.weight: Font.DemiBold
                }
                delegate: TaskRow {
                    id: taskRow
                    width: ListView.view.width
                    selected: page.isSelected(taskId)
                    current: page.currentId === taskId
                    onClicked: mods => { listView.forceActiveFocus(); page.clickRow(taskId, index, mods) }
                    onMenuRequested: (x, y) => {
                        if (!page.isSelected(taskId)) page.selectOnly(taskId, index)
                        const p = taskRow.mapToItem(listView, x, y)
                        page.openMenu(p.x, p.y)
                    }
                    onActionRequested: action => page.runAction(action, [taskId])
                }
                Keys.onDeletePressed: if (page.targetIds().length) removeDialog.ask(page.targetIds())
                Keys.onPressed: e => {
                    if (e.key === Qt.Key_A && (e.modifiers & Qt.ControlModifier)) { page.selectedIds = app.filtered.allIds(); e.accepted = true }
                }
            }
            EmptyState {
                anchors.centerIn: parent
                visible: app.filtered.count === 0
                iconName: search.text ? "search" : "inbox"
                title: search.text ? qsTr("没有匹配的任务") : qsTr("这里还没有任务")
                text: search.text ? qsTr("换个关键词试试") : qsTr("粘贴链接、拖入文件或种子即可开始")
                actionText: search.text ? "" : qsTr("新建下载")
                actionIcon: "plus"
                onAction: page.newRequested()
            }
        }

        TaskDetails {
            id: details
            taskId: page.currentId
            onActionRequested: (action, ids) => page.runAction(action, ids)
        }
    }

    Menu {
        id: menu
        property var menuIds: []
        onTriggered: id => page.runAction(id, menuIds)
    }
    RemoveDialog { id: removeDialog; onRemoved: n => page.toast(qsTr("已删除 %1 个任务").arg(n), "info") }
    PromptDialog {
        id: mirrorDialog
        property var ids: []
        function ask(list) { ids = list; value = ""; open() }
        title: qsTr("添加镜像或 web seed")
        text: qsTr("同一文件的另一个地址, 和原链接一起分段下载; BT 任务作为 web seed (BEP 19)")
        iconName: "link"
        placeholderText: "https://mirror.example.com/file.iso"
        acceptText: qsTr("添加")
        onAccepted: v => { app.addMirror(ids, v); page.toast(qsTr("已添加镜像"), "success") }
    }
    PromptDialog {
        id: exportDialog
        property var ids: []
        function ask(list) { ids = list; value = app.defaultExportPath(); open() }
        title: qsTr("导出 TXT")
        text: qsTr("%1 个任务: 名称、链接、大小, 用制表符分隔").arg(ids.length)
        iconName: "file-down"
        acceptText: qsTr("导出")
        browseText: qsTr("浏览…")
        onBrowse: picker.saveFile(qsTr("导出 TXT"), value, [{ name: qsTr("文本文件"), patterns: ["*.txt"] }],
                                  p => { if (p) value = p })
        onAccepted: v => {
            const n = app.exportTxt(ids, v)
            page.toast(n >= 0 ? qsTr("已导出 %1 个任务").arg(n) : qsTr("无法写入 %1").arg(v), n >= 0 ? "success" : "error")
        }
    }
    SelectFilesDialog { id: selectDialog }
}
