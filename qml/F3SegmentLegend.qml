// F3SegmentLegend: the one legend for every segment / piece map in the details panel (概览 and 分段 share it).
//   F3SegmentLegend { pieces: false; segments: t.segments }   // byte ranges: 已下载 / 正在写入 / 未下载 / 部分写入 …
//   F3SegmentLegend { pieces: true }                          // BT pieces: 已有 / 部分 / 缺少
// The colours are SegmentMap's defaults (Theme.brand, success, warning, destructive, border). 较慢 and 失败 show
// only when a segment is in that state. 部分写入 explains the lighter cells: a cell of the map covers a short
// byte range, and where a segment starts or stops inside it only part of it is written, so it is drawn lighter.
import QtQuick
import QtQuick.Layouts
import HxUi

Flow {
    id: root
    property bool pieces: false
    property var segments: []
    readonly property bool hasSlow: segments.some(s => s.state === "slow")
    readonly property bool hasFailed: segments.some(s => s.state === "failed")
    readonly property var items: pieces
        ? [{ c: Theme.brand, t: qsTr("已有") }, { c: Theme.brand, part: true, t: qsTr("部分") }, { c: Theme.border, t: qsTr("缺少") }]
        : [{ c: Theme.brand, t: qsTr("已下载") }, { c: Theme.success, t: qsTr("正在写入") }]
          .concat(hasSlow ? [{ c: Theme.warning, t: qsTr("较慢") }] : [])
          .concat(hasFailed ? [{ c: Theme.destructive, t: qsTr("失败") }] : [])
          .concat([{ c: Theme.border, t: qsTr("未下载") },
                   { c: Theme.brand, part: true, t: qsTr("浅色：这一小段只写了一部分") }])
    spacing: Theme.space3

    Repeater {
        model: root.items
        delegate: Row {
            id: item
            required property var modelData
            spacing: Theme.space1
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 8; height: 8; radius: 2
                color: item.modelData.part ? Theme.border : item.modelData.c
                Rectangle {
                    anchors.fill: parent
                    visible: item.modelData.part === true
                    radius: 2
                    color: item.modelData.c
                    opacity: 0.5
                }
            }
            Text {
                text: item.modelData.t
                color: Theme.mutedForeground
                font.pixelSize: Theme.fontSmall
            }
        }
    }
}
