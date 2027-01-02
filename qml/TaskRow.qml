// TaskRow: one task in the list, composed from HxUi parts so each state says only what is true.
// Badge from stateLabel; a bar (or the ranges at their real byte offsets, files end to end) only when bytes move
// against an exact size; 更换链接… / 重试 inline on failure; pause / resume, open file, open folder, more on hover;
// double click opens a finished file. Keys (Space, Enter) are left to the page, which acts on the whole selection.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

FocusScope {
    id: row
    required property int index
    required property var model
    readonly property var taskId: model.id
    readonly property string taskState: model.state || ""
    // list roles converted once per change, shared by the helpers below (Fmt.plainList)
    readonly property var fileList: Fmt.plainList(model.files)
    readonly property int files: Fmt.fileCount(model.fileCount, fileList)
    readonly property var badge: Fmt.rowBadge(taskState, model.stateLabel)
    readonly property var acts: Fmt.rowActions(taskState, model.error, model.engine)
    readonly property bool hasBar: Fmt.rowHasBar(taskState, model.total, model.done, model.engine, model.totalExact)
    readonly property string note: Fmt.rowNote({
        state: taskState,
        engine: model.engine,
        error: model.error,
        connections: model.connections,
        seeds: model.seeds,
        downSpeed: model.downSpeed,
        fileCount: model.fileCount,
        files: fileList,
        waitReason: model.waitReason,
        stage: model.stage,
        finishedAt: model.finishedAt,
        source: model.source
    })
    readonly property string sizeText: Fmt.rowSize({
        state: taskState,
        total: model.total,
        done: model.done,
        fileCount: model.fileCount,
        files: fileList,
        engine: model.engine,
        totalExact: model.totalExact
    }, HxUtil.formatBytes)
    // the ranges at their real offsets replace the bar while bytes move (multi-file: every wanted file end to
    // end, a line where one file ends); null when only a plain done / total bar is true
    readonly property var mapSegments: hasBar && model.done > 0 ? Fmt.rowMapSegments({
        total: model.total,
        engine: model.engine,
        segments: Fmt.plainList(model.segments),
        files: fileList,
        fileCount: model.fileCount
    }) : null
    readonly property bool bySegments: mapSegments !== null
    readonly property var fileBounds: bySegments ? Fmt.fileBounds({ files: fileList, fileCount: model.fileCount }) : []
    property bool compact: false
    readonly property string speedText: {
        const parts = []
        if (taskState === "downloading" && model.downSpeed > 0) parts.push("↓ " + HxUtil.formatSpeed(model.downSpeed))
        if (model.upSpeed > 0 || taskState === "seeding") parts.push("↑ " + HxUtil.formatSpeed(model.upSpeed || 0))
        if (taskState === "downloading" && model.total > 0 && model.eta >= 0 && model.totalExact !== false)
            parts.push(qsTr("剩余 %1").arg(Fmt.eta(model.eta)))
        return parts.join(" · ")
    }
    readonly property bool showSpeed: taskState === "downloading" && model.downSpeed > 0 || taskState === "seeding"
    // the kind tile: a token pair (ink, soft fill) per kind; a multi-file task is a folder
    readonly property string kind: files > 0 ? "folder" : (model.category || "")
    readonly property color tint: ({
            folder: Theme.warning,
            video: Theme.info,
            audio: Theme.success,
            program: Theme.brand,
            torrent: Theme.brand
        })[kind] || Theme.mutedForeground
    readonly property color tintSoft: ({
            folder: Theme.warningSoft,
            video: Theme.infoSoft,
            audio: Theme.successSoft,
            program: Theme.brandSoft,
            torrent: Theme.brandSoft
        })[kind] || Theme.muted

    property bool selected: false
    property bool current: false
    readonly property bool hovered: hover.hovered
    signal clicked(int modifiers)
    signal menuRequested(real x, real y)
    signal actionRequested(string action)

    function activate() {
        const a = Fmt.rowActivate(taskState);
        if (a !== "")
            actionRequested(a);
    }

    implicitWidth: 560
    implicitHeight: compact ? 40 : 64
    activeFocusOnTab: true
    Accessible.role: Accessible.ListItem
    Accessible.name: model.name + ", " + badge.text + (sizeText ? ", " + sizeText : "")
    Accessible.selected: selected

    Keys.onMenuPressed: menuRequested(width - Theme.space4, height)

    HoverHandler {
        id: hover
    }
    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusMd
        color: row.selected ? Theme.brandSoft : Theme.hover
        opacity: row.selected || row.hovered ? 1 : 0
        Behavior on opacity {
            NumberAnimation {
                duration: Theme.durFast
            }
        }
    }
    FocusRing {
        anchors.fill: parent
        shown: row.activeFocus
        anchors.margins: -1
        radius: Theme.radiusMd + 1
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onPressed: row.forceActiveFocus(Qt.MouseFocusReason)
        onClicked: m => m.button === Qt.RightButton ? row.menuRequested(m.x, m.y) : row.clicked(m.modifiers)
        onDoubleClicked: m => {
            if (m.button === Qt.LeftButton)
                row.activate();
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.space3
        anchors.rightMargin: Theme.space2
        spacing: Theme.space3

        Rectangle {
            implicitWidth: row.compact ? 26 : 34
            implicitHeight: implicitWidth
            radius: Theme.radiusSm
            color: row.tintSoft
            Icon {
                objectName: "kindIcon"
                anchors.centerIn: parent
                name: row.files > 0 ? "folder" : Fmt.categoryIcon(row.model.category)
                size: row.compact ? 15 : 18
                color: row.tint
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: row.compact ? 3 : 5
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2
                Text {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 100
                    text: row.model.name || ""
                    elide: Text.ElideMiddle
                    color: row.taskState === "failed" ? Theme.mutedForeground : Theme.foreground
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.Medium
                }
                // compact: the meta line moves up beside the name
                Text {
                    objectName: "compactMeta"
                    visible: row.compact && text.length > 0
                    Layout.maximumWidth: row.width * 0.55
                    text: [row.sizeText, row.note, row.speedText].filter(s => s).join(" · ")
                    elide: Text.ElideLeft
                    color: row.taskState === "failed" ? Theme.destructive : Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                    font.features: {
                        "tnum": 1
                    }
                }
                Badge {
                    objectName: "stateBadge"
                    text: row.badge.text
                    tone: row.badge.tone
                    dot: row.badge.dot
                }
            }
            // made only while bytes move by ranges (a queued, finished or failed row has none)
            Item {
                Layout.fillWidth: true
                implicitHeight: mapLoader.item ? mapLoader.item.implicitHeight : 0
                visible: row.bySegments
                Loader {
                    id: mapLoader
                    width: parent.width
                    active: row.bySegments
                    sourceComponent: SegmentMap {
                        objectName: "segmentMap"
                        hoverEnabled: false
                        thickness: row.compact ? 3 : 4
                        segments: row.bySegments ? row.mapSegments : []
                        total: row.bySegments ? row.model.total : 0
                    }
                }
                // where one file ends and the next begins: real byte positions, not decoration
                Repeater {
                    model: row.fileBounds
                    Rectangle {
                        required property real modelData
                        objectName: "fileBound"
                        x: Math.round(modelData * (parent ? parent.width : 0)) - 1
                        width: 2
                        height: parent ? parent.height : 0
                        color: Theme.background
                    }
                }
            }
            ProgressBar {
                objectName: "progressBar"
                Layout.fillWidth: true
                visible: row.hasBar && !row.bySegments
                thickness: row.compact ? 3 : 4
                value: row.model.total > 0 ? Math.min(1, row.model.done / row.model.total) : 0
                tone: row.taskState === "paused" ? "warning" : row.taskState === "failed" ? "danger" : "brand"
            }
            RowLayout {
                Layout.fillWidth: true
                visible: !row.compact
                spacing: Theme.space3
                Text {
                    objectName: "sizeText"
                    visible: text.length > 0
                    text: row.sizeText
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                    font.features: {
                        "tnum": 1
                    }
                }
                Item {
                    Layout.fillWidth: true
                }
                Text {
                    objectName: "noteText"
                    Layout.maximumWidth: row.width * 0.5
                    visible: text.length > 0
                    text: row.note
                    elide: Text.ElideRight
                    color: row.taskState === "failed" ? Theme.destructive : row.taskState === "selecting" ? Theme.warning : Theme.mutedForeground
                    font.pixelSize: Theme.fontCaption
                }
                Row {
                    visible: row.showSpeed
                    spacing: Theme.space3
                    // two fixed items, not a Repeater over a literal: that array is new on every speed tick and
                    // theme change, and a Repeater makes its delegates again each time
                    Row {
                        visible: row.taskState === "downloading"
                        spacing: 2
                        Icon { anchors.verticalCenter: parent.verticalCenter; name: "arrow-down"; size: 12; color: Theme.chart2 }
                        Text {
                            text: HxUtil.formatSpeed(row.model.downSpeed)
                            color: Theme.foreground
                            font.pixelSize: Theme.fontCaption
                            font.features: { "tnum": 1 }
                        }
                    }
                    Row {
                        visible: row.model.upSpeed > 0 || row.taskState === "seeding"
                        spacing: 2
                        Icon { anchors.verticalCenter: parent.verticalCenter; name: "arrow-up"; size: 12; color: Theme.chart1 }
                        Text {
                            text: HxUtil.formatSpeed(row.model.upSpeed)
                            color: Theme.foreground
                            font.pixelSize: Theme.fontCaption
                            font.features: { "tnum": 1 }
                        }
                    }
                    Text {
                        objectName: "etaText"
                        visible: row.taskState === "downloading" && row.model.total > 0 && row.model.eta >= 0
                                 && row.model.totalExact !== false
                        text: qsTr("剩余 %1").arg(Fmt.eta(row.model.eta))
                        color: Theme.mutedForeground
                        font.pixelSize: Theme.fontCaption
                        font.features: {
                            "tnum": 1
                        }
                    }
                }
            }
        }

        // 更换链接… / 重试: only a failed row has one, so only a failed row makes it
        Loader {
            active: row.acts.inline !== null
            visible: active
            sourceComponent: Button {
                objectName: "inlineButton"
                size: "sm"
                focusPolicy: Qt.NoFocus
                kind: row.acts.inline ? row.acts.inline.kind : "secondary"
                iconName: row.acts.inline ? row.acts.inline.icon : ""
                text: row.acts.inline ? row.acts.inline.text : ""
                onClicked: row.actionRequested(row.acts.inline.id)
            }
        }

        // fixed width (three 28 px buttons) so badges line up whichever buttons a state has
        Item {
            Layout.preferredWidth: 88
            Layout.preferredHeight: 28
            // made the first time the row is hovered, selected or focused: each IconButton carries its own tooltip popup,
            // and four of them per row were most of what a new row cost (a burst of added tasks, a long list)
            Loader {
                id: actionsLoader
                readonly property bool shown: row.hovered || row.selected || row.activeFocus
                anchors.right: parent.right
                active: false
                onShownChanged: if (shown) active = true
                Component.onCompleted: if (shown) active = true
                sourceComponent: Row {
                    id: actions
                    spacing: 2
                    opacity: actionsLoader.shown ? 1 : 0
                    // hidden, not just transparent: an unseen row's icons must not draw over the list
                    visible: opacity > 0
                    enabled: actionsLoader.shown
                    Behavior on opacity {
                        NumberAnimation {
                            duration: Theme.durFast
                        }
                    }
                    IconButton {
                        objectName: "toggleButton"
                        size: 28
                        visible: row.acts.toggle !== null
                        focusPolicy: Qt.NoFocus
                        iconName: row.acts.toggle ? row.acts.toggle.icon : ""
                        tip: row.acts.toggle ? row.acts.toggle.text : ""
                        onClicked: row.actionRequested(row.acts.toggle.id)
                    }
                    IconButton {
                        objectName: "openButton"
                        size: 28
                        visible: row.acts.open
                        focusPolicy: Qt.NoFocus
                        iconName: "external-link"
                        tip: qsTr("打开文件")
                        onClicked: row.actionRequested("open")
                    }
                    IconButton {
                        objectName: "folderButton"
                        size: 28
                        focusPolicy: Qt.NoFocus
                        iconName: "folder-open"
                        tip: qsTr("打开所在文件夹")
                        onClicked: row.actionRequested("folder")
                    }
                    IconButton {
                        id: more
                        objectName: "moreButton"
                        size: 28
                        focusPolicy: Qt.NoFocus
                        iconName: "ellipsis"
                        tip: qsTr("更多")
                        onClicked: {
                            const p = more.mapToItem(row, 0, more.height);
                            row.menuRequested(p.x, p.y);
                        }
                    }
                }
            }
        }
    }
}
