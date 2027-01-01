// F3SegmentBlock: one file's segments: optional title line (name, bytes, speed), the map at true in-file offsets
// and the table; hovering a row lights its segment on the map and hovering the map lights the row.
//   F3SegmentBlock { title: file.path; segments: file.segments; total: file.size; done: file.done; speed: file.speed }
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

ColumnLayout {
    id: root
    property string title: ""
    property string icon: "file"
    property var segments: []
    property real total: 0
    property real done: 0
    property real speed: 0
    property int thickness: 14
    property bool table: true
    // the lit segment: a hovered row wins, else the segment under the pointer on the map
    readonly property int lit: tbl.hoverRow >= 0 ? tbl.hoverRow : map.hoverIndex
    spacing: Theme.space2

    RowLayout {
        Layout.fillWidth: true
        visible: root.title !== ""
        spacing: Theme.space2
        Icon { name: root.icon; size: 14; color: Theme.mutedForeground }
        Text {
            Layout.fillWidth: true
            text: root.title
            color: Theme.foreground
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            elide: Text.ElideMiddle
        }
        Text {
            text: root.total > 0
                  ? qsTr("%1 / %2 · %3%").arg(HxUtil.formatBytes(root.done)).arg(HxUtil.formatBytes(root.total))
                        .arg(Math.floor(Math.min(1, root.done / root.total) * 100))
                  : HxUtil.formatBytes(root.done)
            color: Theme.mutedForeground
            font.pixelSize: Theme.fontCaption
            font.features: { "tnum": 1 }
        }
        Text {
            visible: root.speed > 0
            text: Fmt.speed(root.speed, HxUtil.formatBytes)
            color: Theme.foreground
            font.pixelSize: Theme.fontCaption
            font.features: { "tnum": 1 }
        }
    }
    F3SegmentMap {
        id: map
        Layout.fillWidth: true
        visible: root.total > 0 && root.segments.length > 0
        segments: root.segments
        total: root.total
        thickness: root.thickness
        highlight: root.lit
    }
    F3SegmentTable {
        id: tbl
        Layout.fillWidth: true
        visible: root.table && root.segments.length > 0
        segments: root.segments
        highlight: root.lit
    }
}
