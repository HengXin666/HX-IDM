// TaskCellMap: a task's cells as HxUi SegmentMaps: HTTP segments as byte ranges over the size, BT pieces as a
// grid, HLS / DASH fragments as a bar of levels. One map per mode, so a map never mixes segments and levels.
import QtQuick
import QtQuick.Layouts
import HxUi

ColumnLayout {
    id: root
    property var t: ({})
    property int gridRows: 4
    property int thickness: 8
    property bool legend: false
    readonly property var taskSegments: t.segments || []
    readonly property var taskLevels: t.segmentsLevels || []
    readonly property bool bySegments: taskSegments.length > 0 && (t.total || 0) > 0

    visible: bySegments || taskLevels.length > 0
    spacing: 0

    SegmentMap {
        Layout.fillWidth: true
        visible: root.bySegments
        segments: root.taskSegments
        total: root.bySegments ? root.t.total : 0
        thickness: root.thickness
        legend: root.legend
    }
    SegmentMap {
        Layout.fillWidth: true
        visible: !root.bySegments
        levels: root.taskLevels
        rows: root.t.engine === "bt" ? root.gridRows : 1
        thickness: root.thickness
        legend: root.legend
    }
}
