// DetailsPeers: the 用户与 Tracker / 连接与镜像 tab: live counts, the trackers from the magnet link and the
// mirrors (web seeds for BitTorrent) with a button to add one.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

Flickable {
    id: view
    property var t: ({})
    signal addMirror()
    readonly property bool bt: t.engine === "bt"
    clip: true
    contentHeight: col.implicitHeight
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    ColumnLayout {
        id: col
        width: view.width
        spacing: Theme.space3

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space4
            StatTile { Layout.fillWidth: true; value: String(view.t.connections || 0); caption: view.bt ? qsTr("已连接用户") : qsTr("活动连接"); tint: Theme.brand }
            StatTile { Layout.fillWidth: true; visible: view.bt; value: String(view.t.seeds || 0); caption: qsTr("做种"); tint: Theme.success }
            StatTile { Layout.fillWidth: true; value: Fmt.speed(view.t.downSpeed || 0, HxUtil.formatBytes); caption: qsTr("下载"); tint: Theme.chart2 }
            StatTile { Layout.fillWidth: true; visible: view.bt; value: Fmt.speed(view.t.upSpeed || 0, HxUtil.formatBytes); caption: qsTr("上传"); tint: Theme.chart1 }
        }

        Text {
            visible: view.bt
            text: qsTr("Tracker")
            color: Theme.mutedForeground
            font.pixelSize: Theme.fontCaption
            font.weight: Font.DemiBold
        }
        Repeater {
            model: view.bt ? (view.t.trackers || []) : []
            KeyValueRow {
                required property string modelData
                required property int index
                Layout.fillWidth: true
                key: "#" + (index + 1)
                value: modelData
                mono: true
                copyable: true
            }
        }
        Text {
            visible: view.bt && (view.t.trackers || []).length === 0
            text: qsTr("没有 Tracker，只靠 DHT 和 PEX 找用户")
            color: Theme.textFaint
            font.pixelSize: Theme.fontSmall
        }

        RowLayout {
            Layout.fillWidth: true
            Text {
                Layout.fillWidth: true
                text: view.bt ? qsTr("Web seed") : qsTr("镜像")
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontCaption
                font.weight: Font.DemiBold
            }
            Button { size: "sm"; kind: "ghost"; iconName: "plus"; text: view.bt ? qsTr("添加 web seed") : qsTr("添加镜像")
                     onClicked: view.addMirror() }
        }
        Repeater {
            model: view.t.mirrors || []
            KeyValueRow {
                required property string modelData
                required property int index
                Layout.fillWidth: true
                key: "#" + (index + 1)
                value: modelData
                mono: true
                copyable: true
            }
        }
        Text {
            visible: (view.t.mirrors || []).length === 0
            text: view.bt ? qsTr("还没有 web seed") : qsTr("还没有镜像；同一文件的其他地址可以一起分段下载")
            color: Theme.textFaint
            font.pixelSize: Theme.fontSmall
        }
    }
}
