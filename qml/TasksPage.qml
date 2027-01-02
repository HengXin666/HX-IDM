// TasksPage: toolbar, the filtered task list (multi-select, keyboard, context menu, series sections) and the
// details pane of the current task under it.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Page {
    id: page
    scrollable: false
    subtitle: qsTr("%1 个任务").arg(app.filtered.count)

    signal newRequested()
    signal filterRequested(string filter)
    signal toast(string text, string kind)

    property var selectedIds: []
    property var currentId: 0
    // Shift-range anchor: a task id, so a re-sort or a row leaving the view does not move it
    property var anchorId: 0
    property alias detailsTab: details.tab
    property alias list: listView
    property real split: 0.5
    property alias searchText: search.text
    property alias removeDialog: removeDialog
    property alias relinkDialog: relinkDialog
    property alias detailsCollapsed: details.collapsed
    property bool showDetails: Fmt.settingOn(app.setting("ui/showDetails", true), true)
    // 紧凑: one-line rows (name, size, state, speed beside each other, a thin bar under them)
    property bool compact: Fmt.settingOn(app.setting("ui/compactRows", false), false)
    // the pane only takes room when there is a task to show
    readonly property bool detailsShown: showDetails && !!currentId

    // the selection's states. The model's statesOf / stateRev (bumped on state changes only) when it has them;
    // else every task change re-reads each selected task
    property int stateRev: 0
    readonly property bool cheapStates: typeof app.tasks.statesOf === "function" && app.tasks.stateRev !== undefined
    readonly property var pausable: ["downloading", "queued", "resolving", "seeding", "verifying"]
    readonly property var resumable: ["paused", "failed"]
    readonly property var selStates: {
        const ids = targetIds()
        if (cheapStates) {
            app.tasks.stateRev
            return Array.from(app.tasks.statesOf(ids))
        }
        page.stateRev
        return ids.map(id => app.tasks.get(id).state)
    }
    readonly property bool canPause: selStates.some(s => pausable.indexOf(s) >= 0)
    readonly property bool canResume: selStates.some(s => resumable.indexOf(s) >= 0)
    readonly property bool oneSelecting: selStates.length === 1 && selStates[0] === "selecting"
    // what 全部开始 picks up: paused and failed tasks
    readonly property int pausedTotal: (app.tasks.counts.paused || 0) + (app.tasks.counts.failed || 0)
    readonly property int activeTotal: app.tasks.counts.downloading || 0

    // sorting needs TaskFilterModel.sortKey / sortDescending; hidden until the model has them
    readonly property bool canSort: app.filtered.sortKey !== undefined
    readonly property var sortNames: ({ name: qsTr("名称"), size: qsTr("大小"), progress: qsTr("进度"), time: qsTr("时间") })

    Connections {
        target: page.cheapStates ? null : app.tasks
        function onTaskUpdated() { page.stateRev++ }
    }
    Connections {
        target: page.cheapStates ? null : app.tasks
        function onCountsChanged() { page.stateRev++ }
    }
    Connections {
        target: app.filtered
        // a task that left the view (filter, search, removal) leaves the selection too
        function onCountChanged() { page.prune() }
    }

    // the list's keyboard focus (and its focus ring) sits on the current task, not on row 0
    onCurrentIdChanged: listView.currentIndex = currentId ? app.filtered.rowOfId(currentId) : -1

    Component.onCompleted: {
        if (canSort) {
            app.filtered.sortKey = app.setting("ui/sortKey", "time")
            app.filtered.sortDescending = Fmt.settingOn(app.setting("ui/sortDescending", true), true)
        }
        listView.forceActiveFocus()
    }

    function closeOverlays() {
        menu.close(); sortMenu.close(); removeDialog.close(); mirrorDialog.close(); exportDialog.close(); selectDialog.close()
        relinkDialog.close()
    }

    function prune() {
        const kept = selectedIds.filter(id => app.filtered.rowOfId(id) >= 0)
        if (kept.length !== selectedIds.length) selectedIds = kept
        if (currentId && app.filtered.rowOfId(currentId) < 0) currentId = kept.length ? kept[0] : 0
    }
    function clearSelection() { selectedIds = []; anchorId = 0 }
    function isSelected(id) { return selectedIds.indexOf(id) >= 0 }
    function selectOnly(id) { selectedIds = [id]; currentId = id; anchorId = id }
    // the anchor's row now, -1 when it left the view
    function anchorRow() { return anchorId ? app.filtered.rowOfId(anchorId) : -1 }
    function rangeIds(from, to) {
        const rows = []
        for (let r = Math.min(from, to); r <= Math.max(from, to); ++r) rows.push(r)
        return app.filtered.idsOfRows(rows)
    }
    function clickRow(id, row, modifiers) {
        const ctrl = modifiers & Qt.ControlModifier
        const from = anchorRow()
        if ((modifiers & Qt.ShiftModifier) && from >= 0) {
            const range = rangeIds(from, row)
            selectedIds = ctrl ? Array.from(new Set(selectedIds.concat(range))) : range
            currentId = id
        } else if (ctrl) {
            const s = selectedIds.slice()
            const at = s.indexOf(id)
            if (at >= 0) s.splice(at, 1); else s.push(id)
            selectedIds = s
            currentId = id
            anchorId = id
        } else {
            selectOnly(id)
        }
    }
    function moveCurrent(step, extend) {
        const n = app.filtered.count
        if (!n) return
        const at = currentId ? app.filtered.rowOfId(currentId) : -1
        const row = Math.max(0, Math.min(n - 1, at < 0 ? 0 : at + step))
        const id = app.filtered.idAt(row)
        const from = anchorRow()
        if (extend && from >= 0) { selectedIds = rangeIds(from, row); currentId = id }
        else selectOnly(id)
        showRow(row)
    }
    // bring a row into view with whole rows only: nothing half-hidden at the top edge
    function showRow(row) {
        if (row < 0) return
        listView.positionViewAtIndex(row, ListView.Contain)
        alignRows(row)
    }
    // the first row start at or below `from` (a row cut there moves on to the next row's start)
    function rowStartFrom(from) {
        const v = listView
        const it = v.itemAtIndex(v.indexAt(Theme.space2, from + 0.5))
        if (!it || it.y >= from - 0.5) return it ? it.y : from
        return it.y + it.height + v.spacing
    }
    function alignRows(keep) {
        const v = listView
        const kept = keep >= 0 ? v.itemAtIndex(keep) : null
        const end = Math.max(v.originY, v.originY + v.contentHeight - v.height)
        if (kept) {
            // any top edge from `low` to kept.y shows the kept row whole; take the first that is a row start
            const low = kept.y + kept.height - v.height
            const whole = v.contentY >= low - 0.5 && v.contentY <= kept.y + 0.5
            const y = whole ? rowStartFrom(v.contentY) : rowStartFrom(Math.max(low, v.originY))
            v.contentY = Math.min(end, y <= kept.y + 0.5 ? y : kept.y)
        } else {
            v.contentY = Math.min(end, rowStartFrom(v.contentY))
        }
    }
    function targetIds() { return selectedIds.length ? selectedIds : (currentId ? [currentId] : []) }
    function idsIn(states) {
        const ids = targetIds()
        return ids.filter((id, i) => states.indexOf(selStates[i]) >= 0)
    }
    // Space: pause what runs, else resume what stopped
    function togglePause() {
        if (canPause) app.pause(idsIn(pausable))
        else if (canResume) app.resume(idsIn(resumable))
    }
    function selectByName(name) {
        const id = app.tasks.idOfName(name)
        if (id) selectOnly(id)
        showRow(Math.max(0, app.filtered.rowOfId(id)))
    }
    function setShowDetails(on) { showDetails = on; app.setSetting("ui/showDetails", on) }
    function setCompact(on) { compact = on; app.setSetting("ui/compactRows", on) }
    function setSort(key, descending) {
        app.filtered.sortKey = key
        app.filtered.sortDescending = descending
        app.setSetting("ui/sortKey", key)
        app.setSetting("ui/sortDescending", descending)
    }
    function openSortMenu() {
        const k = app.filtered.sortKey, d = app.filtered.sortDescending
        sortMenu.model = ["time", "name", "size", "progress"].map(s => ({ id: "sort:" + s, text: sortNames[s],
                                                                          checkable: true, checked: k === s }))
            .concat([{ separator: true },
                     { id: "dir:asc", text: qsTr("升序"), icon: "arrow-up", checkable: true, checked: !d },
                     { id: "dir:desc", text: qsTr("降序"), icon: "arrow-down", checkable: true, checked: d }])
        sortMenu.popup(sortButton, 0, sortButton.height + Theme.space1)
    }
    function runAction(id, ids) {
        switch (id) {
        case "pause": app.pause(ids); break
        case "resume": app.resume(ids); break
        case "remove": removeDialog.ask(ids); break
        case "folder": app.openFolder(ids[0]); break
        case "open": app.openFile(ids[0]); break
        case "copy": app.copyLinks(ids); page.toast(qsTr("已复制 %1 个链接").arg(ids.length), "success"); break
        case "mirror": mirrorDialog.ask(ids); break
        case "export": exportDialog.ask(ids); break
        case "select": selectDialog.openFor(ids[0]); break
        case "relink": relinkDialog.ask(ids[0]); break
        default:
            if (String(id).indexOf("queue:") === 0) {
                app.moveToQueue(ids, String(id).slice(6))
                page.toast(qsTr("已移到队列 %1").arg(Fmt.queueTitle(String(id).slice(6))), "success")
            }
        }
    }
    // Enter / double click: a finished file opens, an undecidable task opens its picker, else its folder
    function activate(id) {
        runAction(Fmt.rowActivate(app.tasks.get(id).state) || "folder", [id])
    }
    function openMenu(x, y) {
        const ids = targetIds()
        if (!ids.length) return
        const t = app.tasks.get(currentId)
        const queues = app.queues.map(q => ({ id: "queue:" + q.name, text: Fmt.queueTitle(q.name),
                                              checkable: true, checked: t.queue === q.name }))
        const items = []
        const relink = ids.length === 1 && t.state === "failed" && t.engine !== "bt" && t.engine !== "multi"
                       && String(t.engine || "").indexOf("plugin.") !== 0 && (t.fileCount || 0) <= 1
        if (ids.length === 1 && t.state === "selecting") items.push({ id: "select", text: qsTr("选择文件…"), icon: "list-tree" })
        // a stale link: a new one first, a plain retry would fail the same way
        if (relink && Fmt.linkExpired(t.error)) items.push({ id: "relink", text: qsTr("更换链接…"), icon: "link" })
        if (canPause) items.push({ id: "pause", text: qsTr("暂停"), icon: "pause", shortcut: "Space" })
        if (canResume || !canPause)
            items.push({ id: "resume", text: t.state === "failed" ? qsTr("重试") : qsTr("继续"), icon: "play",
                         enabled: canResume, shortcut: "Space" })
        if (relink && !Fmt.linkExpired(t.error)) items.push({ id: "relink", text: qsTr("更换链接…"), icon: "link" })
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
    // what an empty list says, per filter
    function emptyInfo() {
        if (search.text)
            return { icon: "search", title: qsTr("没有匹配「%1」的任务").arg(search.text), text: qsTr("换个关键词，或清除搜索"),
                     action: qsTr("清除搜索"), run: () => { search.text = "" } }
        const f = app.filtered.filter
        const add = () => page.newRequested()
        if (f === "downloading")
            return pausedTotal > 0
                ? { icon: "download", title: qsTr("没有正在下载的任务"), text: qsTr("%1 个任务已暂停或失败").arg(pausedTotal),
                    action: qsTr("全部开始"), actionIcon: "play", run: () => app.startAll() }
                : { icon: "download", title: qsTr("没有正在下载的任务"), text: qsTr("粘贴链接或拖入种子开始下载"),
                    action: qsTr("新建下载"), actionIcon: "plus", run: add }
        if (f === "completed")
            return { icon: "circle-check", title: qsTr("还没有完成的下载"), text: qsTr("下载完成的文件会出现在这里"),
                     action: activeTotal > 0 ? qsTr("查看下载中") : qsTr("新建下载"), actionIcon: activeTotal > 0 ? "download" : "plus",
                     run: activeTotal > 0 ? () => page.filterRequested("downloading") : add }
        if (f === "paused")
            return { icon: "pause", title: qsTr("没有暂停的任务"), text: qsTr("暂停的任务会出现在这里"),
                     action: "", run: null }
        if (f === "failed")
            return { icon: "circle-check", title: qsTr("没有出错的任务"), text: qsTr("出错的任务会出现在这里，可一键重试"),
                     action: "", run: null }
        if (f === "selecting")
            return { icon: "list-tree", title: qsTr("没有等待选择的任务"), text: qsTr("新任务默认下载全部文件"),
                     action: qsTr("查看全部"), actionIcon: "layers", run: () => page.filterRequested("all") }
        if (f.indexOf("queue:") === 0)
            return { icon: "list", title: qsTr("队列里没有任务"), text: qsTr("在任务的右键菜单里可以移动到这个队列"),
                     action: qsTr("新建下载"), actionIcon: "plus", run: add }
        if (f.indexOf("cat:") === 0)
            return { icon: "inbox", title: qsTr("这个分类还没有任务"), text: qsTr("按文件类型自动归类"),
                     action: qsTr("新建下载"), actionIcon: "plus", run: add }
        return { icon: "inbox", title: qsTr("这里还没有任务"), text: qsTr("粘贴链接（Ctrl+V）、拖入文件或种子即可开始"),
                 action: qsTr("新建下载"), actionIcon: "plus", run: add }
    }

    actions: [
        Button { kind: "primary"; iconName: "plus"; text: qsTr("新建"); tip: "Ctrl+N"; onClicked: page.newRequested() },
        Button { iconName: "play"; text: qsTr("全部开始"); enabled: page.pausedTotal > 0
                 tip: qsTr("继续所有暂停和失败的任务"); onClicked: app.startAll() },
        Button { iconName: "pause"; text: qsTr("全部暂停"); enabled: page.activeTotal > 0; onClicked: app.pauseAll() }
    ]

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.space2
        SearchField {
            id: search
            Layout.preferredWidth: 260
            placeholderText: qsTr("搜索名称或链接（Ctrl+F）")
            onTextChanged: app.filtered.search = text
            Keys.onEscapePressed: { text = ""; listView.forceActiveFocus() }
        }
        Button {
            id: sortButton
            visible: page.canSort
            size: "sm"
            kind: "ghost"
            iconName: page.canSort && app.filtered.sortDescending ? "arrow-down-wide-narrow" : "arrow-up-down"
            text: page.canSort ? qsTr("按%1").arg(page.sortNames[app.filtered.sortKey] || qsTr("添加顺序")) : ""
            onClicked: page.openSortMenu()
        }
        IconButton {
            iconName: "layers"
            active: app.filtered.groupBySeries
            tip: active ? qsTr("取消按剧集分组") : qsTr("按剧集分组")
            onClicked: app.setSetting("ui/groupBySeries", !app.filtered.groupBySeries)
        }
        Item { Layout.fillWidth: true }

        // selection bar: acts on the selected tasks
        RowLayout {
            visible: page.selectedIds.length > 0
            spacing: Theme.space1
            Text {
                text: qsTr("已选 %1 项").arg(page.selectedIds.length)
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontSmall
                font.features: { "tnum": 1 }
            }
            IconButton { iconName: "x"; size: 28; iconSize: 14; tip: qsTr("取消选择（Esc）"); onClicked: page.clearSelection() }
            Button { size: "sm"; kind: "soft"; visible: page.oneSelecting; iconName: "list-tree"; text: qsTr("选择文件")
                     onClicked: page.runAction("select", page.targetIds()) }
            Button { size: "sm"; iconName: "play"; text: qsTr("继续"); enabled: page.canResume; tip: "Space"
                     onClicked: app.resume(page.idsIn(page.resumable)) }
            Button { size: "sm"; iconName: "pause"; text: qsTr("暂停"); enabled: page.canPause; tip: "Space"
                     onClicked: app.pause(page.idsIn(page.pausable)) }
            IconButton { iconName: "folder-open"; tip: qsTr("打开文件夹"); enabled: page.selectedIds.length === 1
                         onClicked: page.runAction("folder", page.targetIds()) }
            IconButton { iconName: "copy"; tip: qsTr("复制链接"); onClicked: page.runAction("copy", page.targetIds()) }
            IconButton { iconName: "file-down"; tip: qsTr("导出所选为 TXT"); onClicked: exportDialog.ask(page.targetIds()) }
            IconButton { iconName: "trash"; kind: "danger"; tip: qsTr("删除所选（Del）"); onClicked: removeDialog.ask(page.targetIds()) }
        }
        IconButton {
            objectName: "compactToggle"
            iconName: "table"
            active: page.compact
            tip: page.compact ? qsTr("标准行高") : qsTr("紧凑")
            onClicked: page.setCompact(!page.compact)
        }
        IconButton {
            iconName: "panel-right"
            active: page.showDetails
            tip: page.showDetails ? qsTr("隐藏详情（Ctrl+I）") : qsTr("显示详情（Ctrl+I）")
            onClicked: page.setShowDetails(!page.showDetails)
        }
    }

    SplitPane {
        Layout.fillWidth: true
        Layout.fillHeight: true
        orientation: Qt.Vertical
        // a collapsed details pane keeps only its header
        readonly property bool detailsOpen: page.detailsShown && !details.collapsed
        ratio: detailsOpen ? page.split : 1
        resizable: detailsOpen
        onRatioEdited: r => { if (detailsOpen) page.split = r }
        firstMinimum: 160
        secondMinimum: !page.detailsShown ? 0 : details.collapsed ? details.headerHeight : 200

        Item {
            ListView {
                id: listView
                anchors.fill: parent
                clip: true
                model: app.filtered
                spacing: 2
                focus: true
                activeFocusOnTab: true
                currentIndex: -1
                keyNavigationEnabled: false
                boundsBehavior: Flickable.StopAtBounds
                // rows scrolled or pushed out are kept for the next row instead of being made again (a new task at
                // the top pushes one out at the bottom)
                reuseItems: true
                // scrolling lands on whole rows
                snapMode: ListView.SnapToItem
                // the details pane opening shrinks the list: keep the current row whole and in view
                onHeightChanged: Qt.callLater(() => page.showRow(page.currentId ? app.filtered.rowOfId(page.currentId) : -1))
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
                    compact: page.compact
                    onClicked: mods => { listView.forceActiveFocus(); page.clickRow(taskId, index, mods) }
                    onMenuRequested: (x, y) => {
                        if (!page.isSelected(taskId)) page.selectOnly(taskId)
                        const p = taskRow.mapToItem(listView, x, y)
                        page.openMenu(p.x, p.y)
                    }
                    onActionRequested: action => page.runAction(action, [taskId])
                }
                Keys.onDeletePressed: if (page.targetIds().length) removeDialog.ask(page.targetIds())
                Keys.onSpacePressed: page.togglePause()
                Keys.onEscapePressed: page.clearSelection()
                Keys.onReturnPressed: if (page.currentId) page.activate(page.currentId)
                Keys.onEnterPressed: if (page.currentId) page.activate(page.currentId)
                Keys.onUpPressed: e => page.moveCurrent(-1, e.modifiers & Qt.ShiftModifier)
                Keys.onDownPressed: e => page.moveCurrent(1, e.modifiers & Qt.ShiftModifier)
                Keys.onPressed: e => {
                    if (e.key === Qt.Key_A && (e.modifiers & Qt.ControlModifier)) { page.selectedIds = app.filtered.allIds(); e.accepted = true }
                    else if (e.key === Qt.Key_C && (e.modifiers & Qt.ControlModifier) && page.targetIds().length) {
                        page.runAction("copy", page.targetIds()); e.accepted = true
                    }
                }
            }
            EmptyState {
                readonly property var info: app.filtered.count === 0 ? page.emptyInfo() : ({})
                anchors.centerIn: parent
                width: Math.min(parent.width - Theme.space6 * 2, 420)
                visible: app.filtered.count === 0
                iconName: info.icon || "inbox"
                title: info.title || ""
                text: info.text || ""
                actionText: info.action || ""
                actionIcon: info.actionIcon || ""
                onAction: if (info.run) info.run()
            }
        }

        TaskDetails {
            id: details
            visible: page.detailsShown
            taskId: page.currentId
            onActionRequested: (action, ids) => page.runAction(action, ids)
        }
    }

    Shortcut { sequence: "Ctrl+F"; enabled: page.visible; onActivated: search.forceActiveFocus() }
    Shortcut { sequence: "Ctrl+I"; enabled: page.visible; onActivated: page.setShowDetails(!page.showDetails) }

    Menu {
        id: menu
        property var menuIds: []
        onTriggered: id => page.runAction(id, menuIds)
    }
    Menu {
        id: sortMenu
        onTriggered: id => {
            const s = String(id)
            // a new key takes its natural direction: names A to Z, the rest largest / newest first
            if (s.indexOf("sort:") === 0) page.setSort(s.slice(5), s.slice(5) !== "name")
            else page.setSort(app.filtered.sortKey, s === "dir:desc")
        }
    }
    RemoveDialog { id: removeDialog; onRemoved: n => page.toast(qsTr("已删除 %1 个任务").arg(n), "info") }
    PromptDialog {
        id: mirrorDialog
        property var ids: []
        function ask(list) { ids = list; value = ""; open() }
        title: qsTr("添加镜像或 web seed")
        text: qsTr("同一文件的另一个地址，和原链接一起分段下载；BT 任务会把它当作网络种子（web seed）")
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
        text: qsTr("%1 个任务：名称、链接、大小，用制表符分隔").arg(ids.length)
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
    // 更换链接…: a fresh link for a task whose link went stale (403 / 410); the engine keeps the bytes it has
    PromptDialog {
        id: relinkDialog
        objectName: "relinkDialog"
        property var taskId: 0
        function ask(id) { taskId = id; value = ""; open() }
        title: qsTr("更换链接")
        text: qsTr("原链接已失效。粘贴同一文件的新链接（可从来源页重新复制），已下载的部分会保留并从断点继续。")
        iconName: "link"
        placeholderText: "https://"
        acceptText: qsTr("更换并继续")
        onAccepted: v => {
            const url = String(v).trim()
            if (!url) return
            if (typeof app.relink !== "function") { page.toast(qsTr("当前版本还不能更换链接"), "error"); return }
            const ok = app.relink(taskId, url)
            if (ok === false) page.toast(qsTr("无法使用这个链接"), "error")
            else page.toast(qsTr("已更换链接，从断点继续"), "success")
        }
    }
    SelectFilesDialog { id: selectDialog }
}
