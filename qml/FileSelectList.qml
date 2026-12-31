// FileSelectList: files of a torrent / resolver result with a switch per file, sizes and (optionally) progress.
//   FileSelectList { files: [{ index, path, size, done, wanted }]; onToggled: (index, wanted) => ... }
// selectable: false hides the switches (a single-file task). wantedIndices() lists the files switched on.
// Picking files (selectable, no progress) is an HxUi FileTreeSelector; the details pane's per-file progress keeps
// the flat list with a switch per file.
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

ColumnLayout {
    id: list
    property var files: []
    property bool showProgress: false
    property bool selectable: true
    signal toggled(int index, bool wanted)

    readonly property var wantedFiles: files.filter(f => f.wanted)
    readonly property real wantedSize: wantedFiles.reduce((s, f) => s + Math.max(0, f.size), 0)
    function wantedIndices() { return wantedFiles.map(f => f.index) }
    function setAll(on) {
        files.forEach(f => { if (f.wanted !== on) list.toggled(f.index, on) })
    }

    readonly property bool asTree: selectable && !showProgress
    spacing: Theme.space2

    // FileTreeSelector indexes files by position; ours carry their own index.
    function syncTree() {
        if (!asTree) return
        const paths = files.map(f => f.path).join("\n")
        if (paths !== tree.lastPaths) {
            tree.lastPaths = paths
            tree.files = files.map(f => ({ path: f.path, size: Math.max(0, f.size) }))
        }
        const want = []
        files.forEach((f, i) => { if (f.wanted) want.push(i) })
        if (JSON.stringify(want) !== JSON.stringify(tree.checkedFiles)) tree.checkedFiles = want
    }
    onFilesChanged: syncTree()
    onAsTreeChanged: syncTree()
    Component.onCompleted: syncTree()

    FileTreeSelector {
        id: tree
        property string lastPaths: ""
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 120
        visible: list.asTree
        onCheckedFilesChanged: {
            const on = new Set(checkedFiles)
            list.files.forEach((f, i) => { if (f.wanted !== on.has(i)) list.toggled(f.index, on.has(i)) })
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: list.selectable && !list.asTree
        spacing: Theme.space2
        Text {
            Layout.fillWidth: true
            text: qsTr("已选 %1 / %2 个文件 · %3").arg(list.wantedFiles.length).arg(list.files.length)
                  .arg(HxUtil.formatBytes(list.wantedSize))
            color: Theme.mutedForeground
            font.pixelSize: Theme.fontSmall
        }
        Button { size: "sm"; kind: "ghost"; text: qsTr("全选"); onClicked: list.setAll(true) }
        Button { size: "sm"; kind: "ghost"; text: qsTr("全不选"); onClicked: list.setAll(false) }
    }

    ListView {
        visible: !list.asTree
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: Math.min(contentHeight, 36 * 3)
        implicitHeight: contentHeight
        clip: true
        model: list.files
        spacing: 2
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        delegate: Rectangle {
            id: fileRow
            required property var modelData
            width: ListView.view.width
            height: 36
            radius: Theme.radiusSm
            color: rowHover.hovered ? Theme.hover : "transparent"
            HoverHandler { id: rowHover }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.space2
                anchors.rightMargin: Theme.space2
                spacing: Theme.space3
                ToggleSwitch {
                    visible: list.selectable
                    checked: fileRow.modelData.wanted
                    onToggled: list.toggled(fileRow.modelData.index, checked)
                }
                Icon {
                    name: Fmt.fileIcon(fileRow.modelData.path)
                    size: 16
                    color: fileRow.modelData.wanted ? Theme.mutedForeground : Theme.textFaint
                }
                Text {
                    Layout.fillWidth: true
                    text: fileRow.modelData.path
                    color: fileRow.modelData.wanted ? Theme.foreground : Theme.textFaint
                    font.pixelSize: Theme.fontSmall
                    elide: Text.ElideMiddle
                }
                ProgressBar {
                    Layout.preferredWidth: 120
                    visible: list.showProgress
                    value: fileRow.modelData.size > 0 ? (fileRow.modelData.done || 0) / fileRow.modelData.size : 0
                    tone: (fileRow.modelData.done || 0) >= fileRow.modelData.size ? "success" : "brand"
                }
                Text {
                    Layout.preferredWidth: 76
                    horizontalAlignment: Text.AlignRight
                    text: Fmt.bytes(fileRow.modelData.size, HxUtil.formatBytes)
                    color: Theme.mutedForeground
                    font.pixelSize: Theme.fontSmall
                    font.features: { "tnum": 1 }
                }
            }
        }
    }
}
