// TaskDetails: the current task under the list: a header with one status badge and the action the state calls
// for, then only the tabs that mean something for this engine (overview, segments / pieces, files, peers, log).
// tab is the logical tab (0 overview, 1 map, 2 files, 3 peers, 4 log); a hidden one falls back to the overview.
// actionRequested actions: pause, resume, open, folder, mirror and relink (the link is dead: 403 / 410 / expired
// signature; the page should ask for a new URL for this task and continue from the bytes already on disk).
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt
import "F3Segments.js" as Seg

Rectangle {
    id: pane
    property var taskId: 0
    property int tab: 0
    property bool collapsed: false
    property var t: ({})
    property var logLines: []
    signal actionRequested(string action, var ids)

    readonly property int headerHeight: header.implicitHeight + 2 * Theme.space4
    readonly property string st: t.state || ""
    readonly property bool bt: t.engine === "bt"
    readonly property bool http: t.engine === "http" || t.engine === "ftp"
    readonly property var files: t.files || []
    readonly property int fileCount: t.fileCount !== undefined ? t.fileCount : files.length
    readonly property real fileSum: files.reduce((s, f) => s + Math.max(0, f.size || 0), 0)
    // size known from the task, else from its files, else -1
    readonly property real knownTotal: (t.total || 0) > 0 ? t.total : fileSum > 0 ? fileSum : t.total === 0 ? 0 : -1
    // a failed task's reason is in the banner below, so the badge says only 出错
    readonly property string statusLabel: Fmt.rowBadge(st, t.stateLabel).text
    // HLS / DASH totals are extrapolated, and a file of unknown size makes any total a lower bound
    readonly property bool estimate: Fmt.totalIsEstimate(t.engine, st)
    readonly property bool approx: t.totalExact === false && st !== "completed" && st !== "seeding"
    readonly property string sizeText: {
        const size = knownTotal >= 0 ? (approx ? "≈ " : "") + HxUtil.formatBytes(knownTotal) : ""
        if (fileCount > 1) return size ? qsTr("%1 个文件 · %2").arg(fileCount).arg(size) : qsTr("%1 个文件").arg(fileCount)
        return size || qsTr("未知大小")
    }
    readonly property var segments: t.segments || []
    // multi-file: a row per file with its own segments (segments[] where file == row, begin / end in the file)
    readonly property bool perFile: files.length > 1
                                    && (files.some(f => (f.segments || []).length > 0) || segments.some(s => s.file >= 0))
    readonly property var fileRows: perFile ? Seg.fileRows(files, segments) : []
    // connections moving bytes now: the 分段 tab's count and the "N 个连接" in the stats line
    readonly property int liveSegments: Seg.liveCount(segments)
    // a dead link: retrying the same URL fails again, so the primary action is 更换链接… (not for a site engine
    // such as plugin.quark, which resolves its share again itself)
    readonly property bool relink: st === "failed" && t.engine !== "bt" && t.engine !== "multi"
                                  && String(t.engine || "").indexOf("plugin.") !== 0 && (/\b(403|410)\b|过期|失效|expired|signature/i.test(t.error || "")
                                                      || t.httpStatus === 403 || t.httpStatus === 410)
    readonly property real progress: (t.progress || 0) > 0 ? t.progress
        : fileSum > 0 ? files.reduce((s, f) => s + Math.max(0, f.done || 0), 0) / fileSum : 0
    // only byte-true maps: HTTP / multi-file ranges or BT pieces; HLS / DASH fragments are not byte ranges
    readonly property bool hasMap: fileRows.some(r => r.kind === "active" && r.size > 0) || Fmt.cellMapMode(t) !== ""
    // the header bar: real bytes over an exact size only; none for an unknown size, an extrapolated HLS / DASH
    // total or a lower bound (a file of unknown size, totalExact false)
    readonly property bool showBar: knownTotal > 0 && !estimate && !approx
                                    && ["downloading", "paused", "failed", "verifying"].indexOf(st) >= 0
    readonly property bool hasFiles: files.length > 0
    readonly property bool hasPeers: bt || http
    readonly property var tabKeys: [0].concat(hasMap ? [1] : [], hasFiles ? [2] : [], hasPeers ? [3] : [], [4])
    readonly property int shownTab: tabKeys.indexOf(tab) >= 0 ? tab : 0

    // the one action the state calls for: { action, text, icon }
    readonly property var primary: {
        switch (st) {
        case "selecting": return { action: "startAll", text: qsTr("全部下载"), icon: "download" }
        case "queued":
        case "resolving":
        case "downloading": return { action: "pause", text: qsTr("暂停"), icon: "pause" }
        case "seeding": return { action: "pause", text: qsTr("停止做种"), icon: "pause" }
        case "paused": return { action: "resume", text: qsTr("继续"), icon: "play" }
        case "failed": return relink ? { action: "relink", text: qsTr("更换链接…"), icon: "link" }
                                     : { action: "resume", text: qsTr("重试"), icon: "rotate-ccw" }
        case "completed": return fileCount > 1 ? { action: "folder", text: qsTr("打开文件夹"), icon: "folder-open" }
                                               : { action: "open", text: qsTr("打开"), icon: "external-link" }
        }
        return null
    }

    function act(action) {
        if (!taskId) return
        // a task still waiting on a choice starts with the files still ticked (every file when none is);
        // unchecking happens in the files tab
        if (action === "startAll") {
            const wanted = files.filter(f => f.wanted !== false)
            app.resolveSelection(taskId, (wanted.length ? wanted : files).map(f => f.index))
            return
        }
        actionRequested(action, [taskId])
    }
    // Only while the pane is shown: a hidden pane (details off) would rebuild the task 4x a second for nothing;
    // it catches up when it is shown again (#30)
    function reload() {
        if (!visible && taskId) return
        t = taskId ? app.tasks.get(taskId) : ({})
    }
    function reloadLog() {
        if (!visible && taskId) return
        logLines = taskId ? app.taskLog(taskId).map(l => zhLine(l)) : []
    }
    // "HH:mm:ss  message": the message's English state / engine words in Chinese
    function zhLine(l) {
        const cut = String(l).indexOf("  ")
        return cut > 0 ? l.slice(0, cut + 2) + Seg.zhLog(l.slice(cut + 2)) : Seg.zhLog(l)
    }
    function setCollapsed(on) {
        collapsed = on
        app.setSetting("ui/detailsCollapsed", on)
    }
    onTaskIdChanged: { reload(); reloadLog() }
    onVisibleChanged: if (visible) { reload(); reloadLog() }
    Component.onCompleted: {
        const c = app.setting("ui/detailsCollapsed", false)
        collapsed = c === true || c === "true"
        reload(); reloadLog()
    }
    Connections {
        target: app.tasks
        function onTaskUpdated(id) { if (id === pane.taskId) pane.reload() }
    }
    Connections {
        target: app
        function onLogChanged(id) { if (id === pane.taskId) pane.reloadLog() }
    }

    clip: true
    radius: Theme.radiusLg
    color: Theme.card
    border.color: Theme.border

    EmptyState {
        anchors.centerIn: parent
        visible: !pane.collapsed && (!pane.taskId || pane.t.id === undefined)
        iconName: "info"
        title: qsTr("选择一个任务")
        text: qsTr("在这里查看文件、进度和日志")
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.space4
        spacing: Theme.space3
        visible: pane.t.id !== undefined

        RowLayout {
            id: header
            Layout.fillWidth: true
            spacing: Theme.space3
            Icon {
                name: pane.fileCount > 1 ? "folder" : Fmt.categoryIcon(pane.t.category || "")
                size: 20
                color: Theme.brand
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Text {
                    Layout.fillWidth: true
                    text: pane.t.name || ""
                    color: Theme.foreground
                    font.pixelSize: Theme.fontLarge
                    font.weight: Font.DemiBold
                    elide: Text.ElideMiddle
                }
                Text {
                    Layout.fillWidth: true
                    // 「多文件 · 4 个文件」 says it twice: a multi-file task is named by its file count alone
                    text: [pane.t.engine === "multi" ? "" : Fmt.engineText(pane.t.engine || ""), pane.sizeText].filter(s => s).join(" · ")
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                    font.features: { "tnum": 1 }
                    elide: Text.ElideRight
                }
            }
            Badge {
                visible: pane.statusLabel !== ""
                text: pane.statusLabel
                tone: Fmt.stateTone(pane.st)
                dot: pane.st === "downloading" || pane.st === "seeding"
            }
            // a dead link still gets a plain retry, as the second choice
            Button {
                visible: pane.relink
                size: "sm"
                kind: "secondary"
                iconName: "rotate-ccw"
                text: qsTr("重试")
                onClicked: pane.act("resume")
            }
            Button {
                visible: pane.primary !== null
                size: "sm"
                kind: ["selecting", "completed", "failed", "paused"].indexOf(pane.st) >= 0 ? "primary" : "secondary"
                iconName: pane.primary ? pane.primary.icon : ""
                text: pane.primary ? pane.primary.text : ""
                onClicked: pane.act(pane.primary.action)
            }
            IconButton {
                visible: (pane.t.saveDir || "") !== "" && !(pane.primary && pane.primary.action === "folder")
                iconName: "folder-open"
                tip: qsTr("打开所在文件夹")
                onClicked: pane.act("folder")
            }
            IconButton {
                iconName: pane.collapsed ? "chevron-up" : "chevron-down"
                tip: pane.collapsed ? qsTr("展开详情") : qsTr("收起详情")
                onClicked: pane.setCollapsed(!pane.collapsed)
            }
        }

        ProgressBar {
            Layout.fillWidth: true
            // only real bytes over a known size; no bar for an unknown size
            visible: !pane.collapsed && pane.showBar
            value: pane.progress
            tone: pane.st === "failed" ? "danger" : pane.st === "paused" ? "warning" : "brand"
        }

        TabBar {
            Layout.fillWidth: true
            lens: true   // a glass lens between tabs under the liquid material (Theme.lensFx); flat otherwise
            visible: !pane.collapsed
            currentIndex: pane.tabKeys.indexOf(pane.shownTab)
            onActivated: i => pane.tab = pane.tabKeys[i]
            model: pane.tabKeys.map(k => [
                qsTr("概览"),
                // BT: 块 (a piece map, nothing to count); else 分段 with the connections moving bytes now
                pane.bt ? qsTr("块") : pane.liveSegments > 0 ? { text: qsTr("分段"), count: pane.liveSegments } : qsTr("分段"),
                { text: qsTr("文件"), count: pane.fileCount },
                pane.bt ? qsTr("用户与 Tracker") : qsTr("连接与镜像"),
                { text: qsTr("日志"), count: pane.logLines.length }][k])
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !pane.collapsed
            clip: true
            currentIndex: pane.shownTab

            DetailsOverview {
                t: pane.t
                fileCount: pane.fileCount
                sizeText: pane.sizeText
                knownTotal: pane.knownTotal
                approx: pane.approx
                progress: pane.progress
                rows: pane.fileRows
                hasMap: pane.hasMap
                relink: pane.relink
                onActionRequested: action => pane.act(action)
            }
            DetailsSegments { t: pane.t; rows: pane.fileRows; knownTotal: pane.knownTotal; approx: pane.approx }
            FileSelectList {
                files: pane.files
                showProgress: true
                selectable: pane.files.length > 1 && pane.st !== "completed"
                onToggled: (index, wanted) => app.setFileWanted(pane.taskId, index, wanted)
            }
            DetailsPeers {
                t: pane.t
                onAddMirror: pane.act("mirror")
            }
            ColumnLayout {
                spacing: Theme.space2
                RowLayout {
                    Layout.fillWidth: true
                    visible: pane.logLines.length > 0
                    Text {
                        Layout.fillWidth: true
                        text: qsTr("最近 %1 条").arg(pane.logLines.length)
                        color: Theme.mutedForeground
                        font.pixelSize: Theme.fontCaption
                    }
                    IconButton {
                        iconName: "copy"
                        size: 28
                        tip: qsTr("复制日志")
                        onClicked: HxUtil.copyText(pane.logLines.join("\n"))
                    }
                }
                ListView {
                    id: logView
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: pane.logLines.length > 0
                    clip: true
                    model: pane.logLines
                    spacing: 2
                    ScrollBar.vertical: ScrollBar {}
                    onCountChanged: positionViewAtEnd()
                    // lines are "HH:mm:ss  message"
                    delegate: RowLayout {
                        required property string modelData
                        readonly property int cut: modelData.indexOf("  ")
                        readonly property bool bad: /错误|失败|出错/.test(modelData)
                        width: ListView.view.width
                        spacing: Theme.space3
                        Text {
                            Layout.alignment: Qt.AlignTop
                            visible: parent.cut > 0
                            text: parent.cut > 0 ? parent.modelData.slice(0, parent.cut) : ""
                            color: Theme.textFaint
                            font.family: Theme.fontMono
                            font.pixelSize: Theme.fontSmall
                        }
                        Text {
                            Layout.fillWidth: true
                            text: parent.cut > 0 ? parent.modelData.slice(parent.cut + 2) : parent.modelData
                            color: parent.bad ? Theme.destructive : Theme.foreground
                            font.pixelSize: Theme.fontSmall
                            wrapMode: Text.Wrap
                        }
                    }
                }
                EmptyState {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: pane.logLines.length === 0
                    iconName: "file-text"
                    title: qsTr("还没有日志")
                    text: qsTr("连接、重试和出错都会记在这里")
                }
            }
        }
    }
}
