// DetailsOverview: the 概览 tab: the cell map and the task's facts in two columns.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Flickable {
    id: view
    property var t: ({})
    // What the task's engine offers now (a netdisk share: 输入提取码, 清理网盘残留, 命名并解压).
    readonly property var actions: view.t.id ? app.taskActions(view.t.id) : []
    clip: true
    contentHeight: col.implicitHeight
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    ColumnLayout {
        id: col
        width: view.width
        spacing: Theme.space3

        TaskCellMap {
            Layout.fillWidth: true
            t: view.t
            thickness: 10
            gridRows: 4
        }
        MapSummary { visible: (view.t.segmentsLevels || []).length > 0; levels: view.t.segmentsLevels || []; unit: view.t.engine === "bt" ? qsTr("块") : view.t.engine === "http" ? qsTr("格") : qsTr("片") }

        GridLayout {
            Layout.fillWidth: true
            columns: view.width > 640 ? 2 : 1
            columnSpacing: Theme.space6
            rowSpacing: 0
            KeyValueRow { Layout.fillWidth: true; Layout.columnSpan: 2; visible: (view.t.stage || "") !== ""
                          key: qsTr("当前步骤"); value: view.t.stage || "" }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("大小"); value: Fmt.bytes(view.t.total === undefined ? -1 : view.t.total, HxUtil.formatBytes) }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("已下载")
                          value: HxUtil.formatBytes(view.t.done || 0) + "  (" + Math.floor((view.t.progress || 0) * 1000) / 10 + "%)" }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("下载速度"); value: Fmt.speed(view.t.downSpeed || 0, HxUtil.formatBytes) }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("剩余时间"); value: Fmt.eta(view.t.eta === undefined ? -1 : view.t.eta) }
            KeyValueRow { Layout.fillWidth: true; key: view.t.engine === "bt" ? qsTr("节点 / 种子") : qsTr("连接数")
                          value: view.t.engine === "bt" ? (view.t.connections || 0) + " / " + (view.t.seeds || 0) : String(view.t.connections || 0) }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("上传速度"); value: Fmt.speed(view.t.upSpeed || 0, HxUtil.formatBytes) }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("队列"); value: Fmt.queueTitle(view.t.queue || "") }
            KeyValueRow { Layout.fillWidth: true; key: qsTr("创建时间")
                          value: view.t.createdAt ? Qt.formatDateTime(view.t.createdAt, "yyyy-MM-dd HH:mm") : "—" }
            KeyValueRow { Layout.fillWidth: true; Layout.columnSpan: 2; key: qsTr("保存位置"); value: view.t.saveDir || ""
                          mono: true; copyable: true }
            KeyValueRow { Layout.fillWidth: true; Layout.columnSpan: 2; key: qsTr("来源"); value: view.t.source || ""
                          mono: true; copyable: true }
        }

        Flow {
            Layout.fillWidth: true
            visible: view.actions.length > 0
            spacing: Theme.space2
            Repeater {
                model: view.actions
                Button {
                    required property var modelData
                    size: "sm"
                    kind: modelData.suggested ? "primary" : "secondary"
                    text: modelData.label
                    tip: modelData.hint
                    onClicked: actionDialog.openFor(view.t.id, modelData)
                }
            }
        }

        Banner {
            Layout.fillWidth: true
            visible: (view.t.error || "") !== ""
            tone: "error"
            title: qsTr("下载失败")
            text: view.t.error || ""
        }
    }

    TaskActionDialog { id: actionDialog }
}
