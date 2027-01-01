// TaskCellMap: a task's cells as HxUi SegmentMaps, only where each cell is a real byte range:
// HTTP segments at their true [begin, end) offsets over the size; a multi-file task as its files laid end to end
// (F3Segments.taskMap: each segment at its file's offset plus its offset in the file, finished files full);
// else the engine's byte-bucketed map (HTTP cells, BT pieces as a grid). HLS / DASH cells are fragments of
// unknown size, so no map for them. No legend here: the details views use F3SegmentLegend once.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt
import "F3Segments.js" as Seg

ColumnLayout {
    id: root
    property var t: ({})
    property int gridRows: 4
    property int thickness: 8
    readonly property var whole: Seg.taskMap(t)
    readonly property var taskLevels: t.segmentsLevels || []
    // the task offsets replace the in-file ones, so the byte-true check runs on the laid-out map
    readonly property string mode: Fmt.cellMapMode(Object.assign({}, t, { segments: whole.segments, total: whole.total > 0 ? whole.total : t.total }))
    readonly property bool bySegments: mode === "segments"

    visible: mode !== ""
    spacing: 0

    SegmentMap {
        Layout.fillWidth: true
        visible: root.bySegments
        segments: root.bySegments ? root.whole.segments : []
        total: root.bySegments ? root.whole.total : 0
        thickness: root.thickness
        cellSize: 2
    }
    SegmentMap {
        Layout.fillWidth: true
        visible: root.mode === "levels"
        levels: root.mode === "levels" ? root.taskLevels : []
        rows: root.t.engine === "bt" ? root.gridRows : 1
        thickness: root.thickness
    }
}
