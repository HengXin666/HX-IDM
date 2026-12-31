// TaskRow: one task in the list: type tile, name, progress, sizes and ETA, speed, state, hover actions.
// TODO(W6): switch to TransferRow
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Rectangle {
    id: row
    required property int index
    required property var model
    readonly property var taskId: model.id
    readonly property string name: model.name
    readonly property string taskState: model.state
    readonly property real total: model.total
    readonly property real done: model.done
    readonly property real progress: model.progress
    readonly property real downSpeed: model.downSpeed
    readonly property real upSpeed: model.upSpeed
    readonly property real eta: model.eta
    readonly property int connections: model.connections
    readonly property int seeds: model.seeds
    readonly property string engine: model.engine
    readonly property string category: model.category
    readonly property string error: model.error

    property bool selected: false
    property bool current: false
    signal clicked(int modifiers)
    signal menuRequested(real x, real y)
    signal actionRequested(string action)

    readonly property bool running: taskState === "downloading" || taskState === "seeding"
    readonly property bool canPause: running || taskState === "queued" || taskState === "resolving"
    readonly property string tone: Fmt.stateTone(taskState)

    implicitHeight: 60
    radius: Theme.radiusMd
    color: selected ? Theme.brandSoft : hover.hovered ? Theme.hover : "transparent"
    border.color: current && selected ? Theme.brand : "transparent"
    border.width: 1

    HoverHandler { id: hover }
    TapHandler {
        acceptedButtons: Qt.LeftButton
        onTapped: (point, button) => row.clicked(point.modifiers)
        onDoubleTapped: row.actionRequested(row.taskState === "selecting" ? "select" : "folder")
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: point => row.menuRequested(point.position.x, point.position.y)
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.space3
        anchors.rightMargin: Theme.space3
        spacing: Theme.space3

        Rectangle {
            Layout.preferredWidth: 36
            Layout.preferredHeight: 36
            radius: Theme.radiusMd
            color: row.taskState === "failed" ? Theme.destructiveSoft : Theme.muted
            Icon {
                anchors.centerIn: parent
                name: Fmt.categoryIcon(row.category)
                size: 18
                color: row.taskState === "failed" ? Theme.destructive : row.taskState === "completed" ? Theme.success : Theme.brand
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4
            Text {
                Layout.fillWidth: true
                text: row.name
                color: Theme.foreground
                font.pixelSize: Theme.fontBody
                font.weight: Font.Medium
                elide: Text.ElideMiddle
            }
            ProgressBar {
                Layout.fillWidth: true
                value: row.progress
                indeterminate: row.taskState === "resolving"
                tone: row.taskState === "failed" ? "danger" : row.taskState === "completed" || row.taskState === "seeding" ? "success"
                    : row.taskState === "paused" || row.taskState === "selecting" ? "warning" : "brand"
                thickness: 3
            }
            Text {
                Layout.fillWidth: true
                color: row.taskState === "failed" ? Theme.destructive : Theme.mutedForeground
                font.pixelSize: Theme.fontCaption
                font.features: { "tnum": 1 }
                elide: Text.ElideRight
                text: {
                    if (row.taskState === "failed") return row.error
                    if (row.taskState === "selecting") return qsTr("等待选择要下载的文件")
                    if (row.taskState === "resolving") return qsTr("正在解析链接…")
                    const size = row.total > 0 ? HxUtil.formatBytes(row.done) + " / " + HxUtil.formatBytes(row.total)
                                               : HxUtil.formatBytes(row.done)
                    if (row.taskState === "completed") return HxUtil.formatBytes(row.total) + " · " + Fmt.engineText(row.engine)
                    const pct = Math.floor(row.progress * 1000) / 10 + "%"
                    let s = size + " · " + pct
                    if (row.taskState === "downloading") s += " · " + qsTr("剩余 %1").arg(Fmt.eta(row.eta))
                    if (row.engine === "bt" && row.running) s += " · " + qsTr("%1 节点 / %2 种子").arg(row.connections).arg(row.seeds)
                    else if (row.taskState === "downloading") s += " · " + qsTr("%1 连接").arg(row.connections)
                    return s
                }
            }
        }

        ColumnLayout {
            Layout.preferredWidth: 104
            spacing: 2
            visible: row.running
            Text {
                Layout.alignment: Qt.AlignRight
                visible: row.taskState === "downloading"
                text: "↓ " + Fmt.speed(row.downSpeed, HxUtil.formatBytes)
                color: Theme.foreground
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                font.features: { "tnum": 1 }
            }
            Text {
                Layout.alignment: Qt.AlignRight
                visible: row.upSpeed > 0
                text: "↑ " + Fmt.speed(row.upSpeed, HxUtil.formatBytes)
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontCaption
                font.features: { "tnum": 1 }
            }
        }

        Item {
            Layout.preferredWidth: 84
            Layout.fillHeight: true
            Badge {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: !hover.hovered
                text: Fmt.stateText(row.taskState)
                tone: row.tone
                dot: row.running
            }
            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: hover.hovered
                spacing: 2
                IconButton {
                    visible: row.taskState === "selecting"
                    iconName: "list-tree"; size: 28; tip: qsTr("选择文件")
                    onClicked: row.actionRequested("select")
                }
                IconButton {
                    visible: row.taskState !== "selecting" && row.taskState !== "completed"
                    iconName: row.canPause ? "pause" : row.taskState === "failed" ? "refresh-cw" : "play"
                    size: 28
                    tip: row.canPause ? qsTr("暂停") : row.taskState === "failed" ? qsTr("重试") : qsTr("继续")
                    onClicked: row.actionRequested(row.canPause ? "pause" : "resume")
                }
                IconButton {
                    iconName: "folder-open"; size: 28; tip: qsTr("打开文件夹")
                    onClicked: row.actionRequested("folder")
                }
            }
        }
    }
}
