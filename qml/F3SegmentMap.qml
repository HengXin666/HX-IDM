// F3SegmentMap: HxUi SegmentMap plus a highlighted segment, for linking the map with the segment table.
//   F3SegmentMap { segments: segs; total: fileSize; highlight: table.hoverRow }
//   hoverIndex: the segment under the pointer (-1 for none), so the table can light up its row.
// Segments are byte ranges over `total` ([{ begin, end, done, state }]); the highlight box sits at the segment's
// true offset (begin / total of the width), the same scale SegmentMap stretches its cells to. Thin cells
// (cellSize 2) keep the partly written cells at a segment's edges a hairline. No legend here: use
// F3SegmentLegend once per view. Proposed for HX-UI-Qt as SegmentMap.highlight / SegmentMap.hoverIndex.
import QtQuick
import HxUi
import "F3Segments.js" as Seg

Item {
    id: root
    property var segments: []
    property real total: 0
    property int thickness: 10
    property int highlight: -1
    readonly property var hiSeg: highlight >= 0 && highlight < segments.length ? segments[highlight] : null
    readonly property int hoverIndex: map.hoverCell.index >= 0 ? Seg.indexAt(segments, map.hoverCell.begin) : -1

    implicitWidth: 240
    implicitHeight: thickness + 6
    // room for the highlight box above and below the bar


    SegmentMap {
        id: map
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        segments: root.segments
        total: root.total
        thickness: root.thickness
        cellSize: 2
    }
    Rectangle {
        visible: root.hiSeg !== null && root.total > 0
        readonly property real b: root.hiSeg ? Math.max(0, root.hiSeg.begin) : 0
        readonly property real e: root.hiSeg ? (root.hiSeg.end >= 0 ? root.hiSeg.end : root.total) : 0
        // kept inside the map's own width so nothing is drawn past the card's edge
        x: Math.max(0, root.width * b / Math.max(1, root.total) - 2)
        y: (root.height - height) / 2
        width: Math.min(root.width - x, Math.max(4, root.width * (e - b) / Math.max(1, root.total)) + 4)
        height: root.thickness + 6
        radius: 3
        color: Theme.brandSoft
        border.width: 2
        border.color: Theme.foreground
    }
}
