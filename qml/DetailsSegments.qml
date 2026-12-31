// DetailsSegments: the 分段 / 分块 / 分片 tab: the cell map, then one row per HTTP segment with its range,
// progress, speed and state (slow segments are the ones the engine splits and steals from).
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

ColumnLayout {
    id: view
    property var t: ({})
    readonly property var segments: t.segments || []
    readonly property var levels: t.segmentsLevels || []
    spacing: Theme.space3

    // TODO(W6): switch to SegmentMap
    SegmentBar {
        Layout.fillWidth: true
        segments: view.t.mapParts || []
        thickness: 14
        gap: 1
        legend: false
        label: v => qsTr("%1 格").arg(v)
    }
    MapSummary { levels: view.levels; unit: view.t.engine === "bt" ? qsTr("块") : view.t.engine === "http" ? qsTr("格") : qsTr("片") }

    Text {
        Layout.fillWidth: true
        visible: view.segments.length === 0
        text: view.t.engine === "bt" ? qsTr("BitTorrent 按稀有优先取块, 所以完成的块分散在各处") : qsTr("HLS 分片按顺序并发下载, 最前面几片正在进行")
        color: Theme.mutedForeground
        font.pixelSize: Theme.fontSmall
        wrapMode: Text.WordWrap
    }

    ListView {
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: view.segments.length > 0
        clip: true
        model: view.segments
        spacing: 2
        ScrollBar.vertical: ScrollBar {}
        delegate: RowLayout {
            required property var modelData
            required property int index
            width: ListView.view.width
            height: 28
            spacing: Theme.space3
            Text {
                Layout.preferredWidth: 28
                text: "#" + (index + 1)
                color: Theme.textFaint
                font.pixelSize: Theme.fontCaption
                font.family: Theme.fontMono
            }
            Text {
                Layout.preferredWidth: 170
                text: HxUtil.formatBytes(modelData.begin) + " – " + HxUtil.formatBytes(modelData.end)
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontCaption
                font.features: { "tnum": 1 }
                elide: Text.ElideRight
            }
            ProgressBar {
                Layout.fillWidth: true
                value: modelData.progress
                tone: modelData.state === "slow" ? "warning" : modelData.state === "failed" ? "danger"
                    : modelData.state === "done" ? "success" : "brand"
            }
            Text {
                Layout.preferredWidth: 44
                horizontalAlignment: Text.AlignRight
                text: Math.floor(modelData.progress * 100) + "%"
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontCaption
                font.features: { "tnum": 1 }
            }
            Text {
                Layout.preferredWidth: 88
                horizontalAlignment: Text.AlignRight
                text: modelData.speed > 0 ? Fmt.speed(modelData.speed, HxUtil.formatBytes) : "—"
                color: Theme.foreground
                font.pixelSize: Theme.fontCaption
                font.features: { "tnum": 1 }
            }
            Badge {
                Layout.preferredWidth: 56
                text: ({ pending: qsTr("等待"), active: qsTr("下载"), slow: qsTr("慢速"), done: qsTr("完成"),
                         failed: qsTr("失败") })[modelData.state] || modelData.state
                tone: ({ active: "brand", slow: "warning", done: "success", failed: "danger" })[modelData.state] || "neutral"
            }
        }
    }
    Item { Layout.fillHeight: true; visible: view.segments.length === 0 }
}
