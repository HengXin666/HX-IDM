// TaskCellMap: a task's cells as an HxUi SegmentMap: HTTP segments as byte ranges over the size, BT pieces as a
// grid, HLS / DASH fragments as a bar of levels.
import QtQuick
import HxUi

SegmentMap {
    id: map
    property var t: ({})
    property int gridRows: 4
    readonly property var taskSegments: t.segments || []
    readonly property var taskLevels: t.segmentsLevels || []
    readonly property bool bySegments: taskSegments.length > 0 && (t.total || 0) > 0

    visible: bySegments || taskLevels.length > 0
    segments: bySegments ? taskSegments : undefined
    total: bySegments ? t.total : 0
    levels: bySegments ? undefined : taskLevels
    rows: !bySegments && t.engine === "bt" ? gridRows : 1
}
