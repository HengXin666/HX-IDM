// TaskRow: one task in the list, an HxUi TransferRow fed from a TaskListModel row.
// Maps the core's states onto TransferRow's status and its requests onto the page's actions.
import QtQuick
import HxUi
import "Fmt.js" as Fmt

TransferRow {
    id: row
    required property int index
    required property var model
    readonly property var taskId: model.id
    readonly property string taskState: model.state
    readonly property string engine: model.engine
    readonly property int connections: model.connections
    readonly property int seeds: model.seeds

    property bool current: false
    signal menuRequested(real x, real y)
    signal actionRequested(string action)

    readonly property var statusOf: ({ queued: "queued", resolving: "connecting", selecting: "connecting",
        downloading: "downloading", paused: "paused", seeding: "seeding", verifying: "verifying",
        completed: "done", failed: "failed" })

    name: model.name
    totalBytes: model.total
    doneBytes: model.done
    speed: model.downSpeed
    upSpeed: model.upSpeed
    eta: model.eta
    status: statusOf[taskState] || "queued"
    error: model.error
    iconName: Fmt.categoryIcon(model.category)
    detail: {
        if (taskState === "selecting") return qsTr("等待选择要下载的文件")
        if (model.stage && taskState !== "completed" && taskState !== "queued") return model.stage
        if (taskState === "resolving") return qsTr("正在解析链接…")
        if (taskState === "completed") return Fmt.engineText(engine)
        if (engine === "bt" && (taskState === "downloading" || taskState === "seeding"))
            return qsTr("%1 节点 / %2 种子").arg(connections).arg(seeds)
        return ""
    }

    onPauseRequested: actionRequested("pause")
    onResumeRequested: actionRequested("resume")
    onOpenRequested: actionRequested("folder")
    onOpenFolderRequested: actionRequested("folder")
    onActivated: actionRequested(taskState === "selecting" ? "select" : "folder")
    onMoreRequested: (x, y) => menuRequested(x, y)
}
