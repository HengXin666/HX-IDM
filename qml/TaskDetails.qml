// TaskDetails: the current task under the list: overview with the segment / piece map, per-segment speeds,
// files, peers / trackers / mirrors and the task log.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Rectangle {
    id: pane
    property var taskId: 0
    property int tab: 0
    property var t: ({})
    property var logLines: []
    signal actionRequested(string action, var ids)

    readonly property bool bt: t.engine === "bt"
    readonly property bool http: t.engine === "http" || t.engine === "ftp"

    function reload() {
        t = taskId ? app.tasks.get(taskId) : ({})
    }
    function reloadLog() { logLines = taskId ? app.taskLog(taskId) : [] }
    onTaskIdChanged: { reload(); reloadLog() }
    Component.onCompleted: { reload(); reloadLog() }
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
        visible: !pane.taskId || pane.t.id === undefined
        iconName: "info"
        title: qsTr("选择一个任务")
        text: qsTr("在这里查看分段、文件、节点和日志")
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.space4
        spacing: Theme.space3
        visible: pane.t.id !== undefined

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space3
            Icon { name: Fmt.categoryIcon(pane.t.category || ""); size: 18; color: Theme.brand }
            Text {
                Layout.fillWidth: true
                text: pane.t.name || ""
                color: Theme.foreground
                font.pixelSize: Theme.fontLarge
                font.weight: Font.DemiBold
                elide: Text.ElideMiddle
            }
            Badge { text: Fmt.engineText(pane.t.engine || ""); tone: "info" }
            Badge { text: Fmt.stateText(pane.t.state || ""); tone: Fmt.stateTone(pane.t.state || "") }
            Button {
                visible: pane.t.state === "selecting"
                size: "sm"; kind: "primary"; iconName: "list-tree"; text: qsTr("选择文件")
                onClicked: pane.actionRequested("select", [pane.taskId])
            }
        }

        TabBar {
            Layout.fillWidth: true
            currentIndex: pane.tab
            onActivated: i => pane.tab = i
            model: [qsTr("概览"),
                    { text: pane.http ? qsTr("分段") : pane.bt ? qsTr("分块") : qsTr("分片"),
                      count: pane.http ? (pane.t.segments || []).length : 0 },
                    { text: qsTr("文件"), count: (pane.t.files || []).length },
                    pane.bt ? qsTr("节点与 Tracker") : qsTr("连接与镜像"),
                    qsTr("日志")]
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: pane.tab

            DetailsOverview { t: pane.t }
            DetailsSegments { t: pane.t }
            FileSelectList {
                files: (pane.t.files && pane.t.files.length) ? pane.t.files
                     : [{ index: 0, path: pane.t.name || "", size: pane.t.total || 0, done: pane.t.done || 0, wanted: true }]
                showProgress: true
                selectable: (pane.t.files || []).length > 1
                onToggled: (index, wanted) => app.setFileWanted(pane.taskId, index, wanted)
            }
            DetailsPeers {
                t: pane.t
                onAddMirror: pane.actionRequested("mirror", [pane.taskId])
            }
            ListView {
                id: logView
                clip: true
                model: pane.logLines
                ScrollBar.vertical: ScrollBar {}
                onCountChanged: positionViewAtEnd()
                delegate: Text {
                    required property string modelData
                    width: ListView.view.width
                    text: modelData
                    color: modelData.indexOf("错误") >= 0 || modelData.indexOf("失败") >= 0 ? Theme.destructive : Theme.mutedForeground
                    font.family: Theme.fontMono
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.WrapAnywhere
                    topPadding: 2
                    bottomPadding: 2
                }
            }
        }
    }
}
