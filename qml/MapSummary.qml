// MapSummary: the one stats line under a segment / piece map, in bytes so it matches the percentage:
//   "2 个文件在下载 · 8 个连接 · 1.0 GB / 1.8 GB", "8 个连接 · 2.9 GB / 5.7 GB",
//   BT: "33 个用户 · 4.2 GB / 5.8 GB · 共 240 块，已有 174 块，每块 ≈ 24 MB".
// Connections are the segments moving bytes now (the same number as the 分段 tab's count); BT uses its peers.
import QtQuick
import HxUi
import "F3Segments.js" as Seg

Text {
    id: root
    property var t: ({})
    property var rows: []              // per-file rows (F3Segments.fileRows) for a multi-file task
    property real total: -1            // the task's known size, -1 unknown
    property bool approx: false        // total is a lower bound: "≈"
    readonly property bool bt: t.engine === "bt"
    readonly property var levels: t.segmentsLevels || []
    readonly property bool moving: t.state === "downloading" || t.state === "seeding"
    readonly property int liveFiles: rows.filter(r => r.live > 0).length
    readonly property int conns: bt ? (moving ? t.connections || 0 : 0) : Seg.liveCount(t.segments)
    readonly property var parts: {
        const p = []
        if (rows.length > 1 && liveFiles > 0) p.push(qsTr("%1 个文件在下载").arg(liveFiles))
        if (conns > 0) p.push(bt ? qsTr("%1 个用户").arg(conns) : qsTr("%1 个连接").arg(conns))
        const done = HxUtil.formatBytes(Math.max(0, t.done || 0))
        p.push(total > 0 ? done + " / " + (approx ? "≈ " : "") + HxUtil.formatBytes(total) : qsTr("已下载 %1").arg(done))
        if (bt && levels.length > 0) {
            const have = levels.filter(l => l >= 255).length
            p.push(qsTr("共 %1 块，已有 %2 块").arg(levels.length).arg(have)
                   + (total > 0 ? qsTr("，每块 ≈ %1").arg(HxUtil.formatBytes(total / levels.length)) : ""))
        }
        return p
    }
    text: parts.join(" · ")
    color: Theme.mutedForeground
    font.pixelSize: Theme.fontCaption
    font.features: { "tnum": 1 }
    wrapMode: Text.WordWrap
}
