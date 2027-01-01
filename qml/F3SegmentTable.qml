// F3SegmentTable: one row per segment (connection) with a header: # / 起始 / 已下载 / 长度 / 速度 / 状态.
//   F3SegmentTable { segments: segs; highlight: map.hoverIndex }   // hoverRow: the row under the pointer, -1 none
// Every row is laid out (no inner scroll): put it in a Flickable so a long table scrolls with the rest of the view.
// 状态 is plain coloured text, not a pill, so it does not read as a button. 已下载 is this segment's own bytes.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt
import "F3Segments.js" as Seg

ColumnLayout {
    id: root
    property var segments: []
    property int highlight: -1
    property int hoverRow: -1
    readonly property var stateText: ({ pending: qsTr("等待"), active: qsTr("下载中"), slow: qsTr("较慢"),
                                        done: qsTr("已完成"), failed: qsTr("失败") })
    function stateColor(s) {
        return s === "active" ? Theme.success : s === "slow" ? Theme.warning : s === "failed" ? Theme.destructive
             : s === "done" ? Theme.mutedForeground : Theme.textFaint
    }
    spacing: 0

    component Cell: Text {
        property bool head: false
        color: head ? Theme.textFaint : Theme.foreground
        font.pixelSize: Theme.fontCaption
        font.weight: head ? Font.DemiBold : Font.Normal
        font.features: { "tnum": 1 }
        elide: Text.ElideRight
    }
    // the column widths, shared by the header and the rows
    readonly property var widths: [32, -1, 150, 80, 88, 56]

    RowLayout {
        Layout.fillWidth: true
        Layout.preferredHeight: 26
        spacing: Theme.space3
        Cell { head: true; Layout.preferredWidth: root.widths[0]; text: "#"; leftPadding: Theme.space2 }
        Cell { head: true; Layout.fillWidth: true; Layout.minimumWidth: 70; text: qsTr("起始") }
        Cell { head: true; Layout.preferredWidth: root.widths[2]; text: qsTr("已下载"); horizontalAlignment: Text.AlignRight }
        Cell { head: true; Layout.preferredWidth: root.widths[3]; text: qsTr("长度"); horizontalAlignment: Text.AlignRight }
        Cell { head: true; Layout.preferredWidth: root.widths[4]; text: qsTr("速度"); horizontalAlignment: Text.AlignRight }
        Cell { head: true; Layout.preferredWidth: root.widths[5]; text: qsTr("状态"); rightPadding: Theme.space2 }
    }
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }

    Repeater {
        model: root.segments.length   // a count: the rows stay, their values follow segments (#28)
        delegate: Item {
            id: segRow
            required property int index
            readonly property var modelData: root.segments[index] || ({})
            readonly property real len: Seg.segLength(modelData)
            readonly property real got: Seg.segDone(modelData)
            readonly property bool lit: root.highlight === index || hover.hovered
            Layout.fillWidth: true
            Layout.preferredHeight: 28
            HoverHandler {
                id: hover
                onHoveredChanged: {
                    if (hovered) root.hoverRow = segRow.index
                    else if (root.hoverRow === segRow.index) root.hoverRow = -1
                }
            }
            Rectangle {
                anchors.fill: parent
                visible: segRow.lit
                radius: Theme.radiusSm
                color: Theme.hover
                border.width: root.highlight === segRow.index ? 1 : 0
                border.color: Theme.borderStrong
            }
            RowLayout {
                anchors.fill: parent
                spacing: Theme.space3
                Cell { Layout.preferredWidth: root.widths[0]; leftPadding: Theme.space2; text: String(segRow.index + 1)
                       color: Theme.textFaint; font.family: Theme.fontMono }
                Cell { Layout.fillWidth: true; Layout.minimumWidth: 70; color: Theme.mutedForeground
                       text: HxUtil.formatBytes(Math.max(0, segRow.modelData.begin)) }
                Cell { Layout.preferredWidth: root.widths[2]; horizontalAlignment: Text.AlignRight
                       text: HxUtil.formatBytes(segRow.got) + (segRow.len > 0 ? "  " + Math.floor(Math.min(1, segRow.got / segRow.len) * 100) + "%" : "") }
                Cell { Layout.preferredWidth: root.widths[3]; horizontalAlignment: Text.AlignRight; color: Theme.mutedForeground
                       text: segRow.len >= 0 ? HxUtil.formatBytes(segRow.len) : qsTr("未知") }
                Cell { Layout.preferredWidth: root.widths[4]; horizontalAlignment: Text.AlignRight
                       text: (segRow.modelData.speed || 0) > 0 ? Fmt.speed(segRow.modelData.speed, HxUtil.formatBytes) : "—"
                       color: (segRow.modelData.speed || 0) > 0 ? Theme.foreground : Theme.textFaint }
                Cell { Layout.preferredWidth: root.widths[5]; rightPadding: Theme.space2
                       text: root.stateText[segRow.modelData.state] || String(segRow.modelData.state || "")
                       color: root.stateColor(segRow.modelData.state) }
            }
        }
    }
}
