// DetailsSegments: the 分段 (HTTP) / 块 (BT) tab. Every map is byte-true (HxUi SegmentMap: each segment at its
// real offset in its file, filled up to what it wrote).
//   single file: the map and the segment table;
//   multi-file: one block per file that has segments (name, its own map at in-file offsets, its table);
//               finished files one line at 100%, others one line (等待 / 已跳过 / their %);
//   BT / byte-bucketed maps: the piece grid.
// One legend and one bytes line on top. The whole tab scrolls, so no table is cut off.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt
import "F3Segments.js" as Seg

Flickable {
    id: view
    property var t: ({})
    property var rows: []              // F3Segments.fileRows for a multi-file task, else []
    property real knownTotal: -1
    property bool approx: false
    readonly property bool perFile: rows.length > 0
    readonly property var segments: t.segments || []
    readonly property var levels: t.segmentsLevels || []
    readonly property bool pieces: !perFile && segments.length === 0 && levels.length > 0
    readonly property bool single: !perFile && segments.length > 0 && (t.total || 0) > 0
    readonly property bool empty: !perFile && !single && !pieces

    clip: true
    contentHeight: col.implicitHeight
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    ColumnLayout {
        id: col
        width: view.width - Theme.space3     // room for the scroll bar
        spacing: Theme.space3

        MapSummary {
            Layout.fillWidth: true
            visible: !view.empty
            t: view.t
            rows: view.rows
            total: view.knownTotal
            approx: view.approx
        }
        F3SegmentLegend {
            Layout.fillWidth: true
            visible: !view.empty
            pieces: view.pieces
            segments: view.segments
        }

        // single file
        F3SegmentBlock {
            Layout.fillWidth: true
            visible: view.single
            segments: view.single ? view.segments : []
            total: view.single ? view.t.total : 0
        }

        // BT pieces / byte-bucketed cells
        TaskCellMap {
            Layout.fillWidth: true
            visible: view.pieces && mode !== ""
            t: view.t
            thickness: 14
            gridRows: 8
        }

        // multi-file: a block per file with segments, one line for the rest. The model is a count, not the rows:
        // rows is a new array on every progress update (4x a second), and an array model would destroy and
        // rebuild every block, map and table row each time (#28: RSS grew for as long as the pane was open)
        Repeater {
            model: view.perFile ? view.rows.length : 0
            delegate: ColumnLayout {
                id: fileItem
                required property int index
                readonly property var modelData: view.rows[index] || ({})
                readonly property bool block: modelData.kind === "active"
                Layout.fillWidth: true
                spacing: Theme.space2

                Rectangle {
                    Layout.fillWidth: true
                    Layout.topMargin: fileItem.block ? Theme.space1 : 0
                    Layout.preferredHeight: 1
                    visible: fileItem.block
                    color: Theme.border
                }
                F3SegmentBlock {
                    Layout.fillWidth: true
                    visible: fileItem.block
                    title: fileItem.modelData.path || ""
                    icon: Fmt.fileIcon(fileItem.modelData.path || "")
                    segments: fileItem.block ? fileItem.modelData.segments : []
                    total: fileItem.modelData.size
                    done: fileItem.modelData.done
                    speed: fileItem.modelData.speed
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 24
                    visible: !fileItem.block
                    spacing: Theme.space2
                    Icon {
                        name: fileItem.modelData.kind === "done" ? "check" : Fmt.fileIcon(fileItem.modelData.path || "")
                        size: 14
                        color: fileItem.modelData.kind === "done" ? Theme.success : Theme.textFaint
                    }
                    Text {
                        Layout.fillWidth: true
                        text: fileItem.modelData.path || ""
                        color: fileItem.modelData.kind === "skipped" ? Theme.textFaint : Theme.mutedForeground
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideMiddle
                    }
                    Text {
                        text: HxUtil.formatBytes(fileItem.modelData.size)
                        visible: fileItem.modelData.size > 0
                        color: Theme.textFaint
                        font.pixelSize: Theme.fontCaption
                        font.features: { "tnum": 1 }
                    }
                    Text {
                        Layout.preferredWidth: 48
                        horizontalAlignment: Text.AlignRight
                        text: ({ done: "100%", waiting: qsTr("等待"), skipped: qsTr("已跳过") })[fileItem.modelData.kind]
                              || (fileItem.modelData.size > 0
                                  ? Math.floor(Math.min(1, fileItem.modelData.done / fileItem.modelData.size) * 100) + "%"
                                  : HxUtil.formatBytes(fileItem.modelData.done))
                        color: fileItem.modelData.kind === "done" ? Theme.success : Theme.mutedForeground
                        font.pixelSize: Theme.fontCaption
                        font.features: { "tnum": 1 }
                    }
                }
            }
        }

        Text {
            Layout.fillWidth: true
            visible: view.empty
            text: view.t.engine === "bt" ? qsTr("还没有块信息；拿到元数据后显示每一块在哪里、有没有下完。")
                                         : qsTr("还没有分段；连接建立后按线程拆分，每段画在它在文件里的真实位置。")
            color: Theme.mutedForeground
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.WordWrap
        }
    }
}
