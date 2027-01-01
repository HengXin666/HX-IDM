// DetailsOverview: the 概览 tab: the byte-true map(s) when there are any (multi-file: one per file being
// fetched), the shared legend and a bytes stats line, then only the facts that are known; speed,
// ETA and connections only while the task transfers.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Flickable {
    id: view
    property var t: ({})
    // What the task's engine offers now (a netdisk share: 输入提取码, 清理网盘残留, 命名并解压).
    readonly property var actions: view.t.id ? app.taskActions(view.t.id) : []
    property int fileCount: 0
    property string sizeText: ""
    property real knownTotal: -1
    property bool approx: false        // the total is an estimate / lower bound: "≈", no percentage
    property real progress: 0
    property var rows: []              // F3Segments.fileRows for a multi-file task, else []
    readonly property var activeRows: finished ? [] : rows.filter(r => r.kind === "active")
    property bool hasMap: false        // a byte-true map is drawn (TaskDetails decides, same rule as the 分段 tab)
    property bool relink: false        // the link is dead (403 / 410 / expired): offer 更换链接…
    signal actionRequested(string action)

    readonly property string st: t.state || ""
    readonly property bool bt: t.engine === "bt"
    readonly property bool transferring: st === "downloading" || st === "seeding"
    // a finished file is one full bar: the map, its legend and "x / x" say nothing the 已下载 row does not
    readonly property bool finished: st === "completed"
    readonly property bool started: (t.done || 0) > 0 || ["downloading", "paused", "seeding", "verifying", "completed", "failed"].indexOf(st) >= 0
    readonly property string doneText: {
        const done = HxUtil.formatBytes(t.done || 0)
        if (knownTotal <= 0) return done
        if (approx) return qsTr("%1 / ≈ %2").arg(done).arg(HxUtil.formatBytes(knownTotal))
        // whole percent, floored: the same number the task list shows
        return qsTr("%1 / %2（%3%）").arg(done).arg(HxUtil.formatBytes(knownTotal))
            .arg(Math.floor(Math.min(1, progress) * 100))
    }

    clip: true
    contentHeight: col.implicitHeight
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    ColumnLayout {
        id: col
        width: view.width - Theme.space3     // room for the scroll bar
        spacing: Theme.space3

        Banner {
            Layout.fillWidth: true
            visible: view.st === "failed"
            tone: "error"
            title: qsTr("下载失败")
            text: (view.t.error || "") + (view.relink ? qsTr("。链接已失效，重试也会被拒绝；请用「更换链接…」换成新地址。") : "")
        }

        // single file / BT: the whole task as one byte-true map
        TaskCellMap {
            Layout.fillWidth: true
            // TaskCellMap hides itself with nothing to draw; keep that rule here since visible is set
            visible: view.rows.length === 0 && mode !== "" && !view.finished
            t: view.t
            thickness: 10
            gridRows: 4
        }
        // multi-file: every file with segments, each map at the true offsets inside that file
        Repeater {
            model: view.activeRows.length   // a count: the maps stay while their values change (#28)
            delegate: ColumnLayout {
                required property int index
                readonly property var modelData: view.activeRows[index] || ({})
                Layout.fillWidth: true
                spacing: Theme.space1
                Text {
                    Layout.fillWidth: true
                    text: modelData.path || ""
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                    elide: Text.ElideMiddle
                }
                F3SegmentMap {
                    Layout.fillWidth: true
                    visible: modelData.size > 0
                    segments: modelData.segments
                    total: modelData.size
                    thickness: 8
                }
            }
        }
        F3SegmentLegend {
            Layout.fillWidth: true
            visible: view.hasMap && !view.finished
            pieces: view.rows.length === 0 && (view.t.segments || []).length === 0
            segments: view.t.segments || []
        }
        MapSummary {
            Layout.fillWidth: true
            visible: view.hasMap && !view.finished
            t: view.t
            rows: view.rows
            total: view.knownTotal
            approx: view.approx
        }

        GridLayout {
            Layout.fillWidth: true
            columns: view.width > 640 ? 2 : 1
            columnSpacing: Theme.space6
            rowSpacing: 0
            // a composite job's step (转存 / 取直链 / 下载 2/5); it stays on a failed task: where it stopped
            KeyValueRow { Layout.fillWidth: true; Layout.columnSpan: parent.columns; visible: (view.t.stage || "") !== "" && !view.finished
                          key: view.st === "failed" ? qsTr("失败步骤") : qsTr("当前步骤"); value: view.t.stage || "" }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("大小"); value: view.sizeText }
            KeyValueRow { Layout.fillWidth: true; visible: view.started; key: qsTr("已下载"); value: view.doneText }
            KeyValueRow { Layout.fillWidth: true; visible: view.st === "downloading"; key: qsTr("下载速度")
                          value: Fmt.speed(view.t.downSpeed || 0, HxUtil.formatBytes) }
            KeyValueRow { Layout.fillWidth: true; visible: view.st === "downloading" && view.t.eta !== undefined && view.t.eta >= 0
                          key: qsTr("剩余时间"); value: Fmt.eta(view.t.eta === undefined ? -1 : view.t.eta) }
            KeyValueRow { Layout.fillWidth: true; visible: view.transferring
                          key: view.bt ? qsTr("用户 / 做种") : qsTr("连接数")
                          value: view.bt ? qsTr("%1 个用户 · %2 个做种").arg(view.t.connections || 0).arg(view.t.seeds || 0)
                                   : String(view.t.connections || 0) }
            KeyValueRow { Layout.fillWidth: true; visible: view.bt && view.transferring; key: qsTr("上传速度")
                          value: Fmt.speed(view.t.upSpeed || 0, HxUtil.formatBytes) }
            KeyValueRow { Layout.fillWidth: true; visible: (view.t.engine || "") !== ""; key: qsTr("类型")
                          value: Fmt.engineText(view.t.engine || "") }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("队列"); value: Fmt.queueTitle(view.t.queue || "") }
            KeyValueRow { Layout.fillWidth: true; visible: !!view.t.createdAt; key: qsTr("创建时间")
                          value: view.t.createdAt ? Qt.formatDateTime(view.t.createdAt, "yyyy-MM-dd HH:mm") : "" }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("完成时间")
                          readonly property var at: view.t.finishedAt ? new Date(view.t.finishedAt) : null
                          visible: view.finished && !!at && !isNaN(at.getTime())
                          value: visible ? Qt.formatDateTime(at, "yyyy-MM-dd HH:mm") : "" }
            RowLayout {
                Layout.fillWidth: true
                Layout.columnSpan: parent.columns
                visible: (view.t.saveDir || "") !== ""
                spacing: Theme.space1
                KeyValueRow { Layout.fillWidth: true; key: qsTr("保存位置"); value: view.t.saveDir || ""
                              mono: true; copyable: true }
                IconButton { iconName: "folder-open"; size: 28; tip: qsTr("打开所在文件夹")
                             onClicked: view.actionRequested("folder") }
            }
            KeyValueRow { Layout.fillWidth: true; Layout.columnSpan: parent.columns; visible: (view.t.source || "") !== ""
                          key: qsTr("来源"); value: view.t.source || ""; mono: true; copyable: true }
        }

        // what the task's engine offers now (a netdisk share: 输入提取码, 清理网盘残留, 命名并解压)
        Flow {
            Layout.fillWidth: true
            visible: view.actions.length > 0
            spacing: Theme.space2
            Repeater {
                model: view.actions.length
                Button {
                    required property int index
                    readonly property var modelData: view.actions[index] || ({})
                    size: "sm"
                    kind: modelData.suggested ? "primary" : "secondary"
                    text: modelData.label
                    tip: modelData.hint
                    onClicked: actionDialog.openFor(view.t.id, modelData)
                }
            }
        }
    }

    TaskActionDialog { id: actionDialog }
}
