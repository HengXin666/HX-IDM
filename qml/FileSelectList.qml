// FileSelectList: files of a torrent / resolver result with a check per file, sizes and (optionally) progress.
//   FileSelectList { files: [{ index, path, size, done, wanted }]; onToggled: (index, wanted) => ... }
// selectable: false hides the checks (a single-file task). wantedIndices() lists the files checked.
// Picking (selectable, no progress) is an HxUi FileTreeSelector with quick picks above it: one chip per file kind
// present (仅视频 ...) and 跳过小文件; the details pane's per-file progress keeps the flat list.
// The tree lists the biggest files first (sortBySize; unknown sizes last) and drops a root folder every path
// shares (stripRoot: the caller already shows that name); folders still come before files (FileTreeModel), so
// when files sit next to folders at the top the folders start closed.
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import HxUi
import "Fmt.js" as Fmt

ColumnLayout {
    id: list
    property var files: []
    property bool showProgress: false
    property bool selectable: true
    property bool quickPicks: true         // the kind / size chips
    property real smallFile: 1024 * 1024   // 跳过小文件 drops files under this
    property bool sortBySize: true
    property bool stripRoot: true
    signal toggled(int index, bool wanted)

    readonly property var wantedFiles: files.filter(f => f.wanted)
    readonly property real wantedSize: wantedFiles.reduce((s, f) => s + Math.max(0, f.size), 0)
    readonly property real totalSize: files.reduce((s, f) => s + Math.max(0, f.size), 0)
    function wantedIndices() { return wantedFiles.map(f => f.index) }
    function setAll(on) { selectWhere(() => on) }

    // Checks exactly the files pred(file) accepts; one tree update, then toggled for each change.
    function selectWhere(pred) {
        if (asTree) {
            const want = []
            orderOf(files).forEach((p, t) => { if (pred(files[p])) want.push(t) })
            tree.checkedFiles = want
            return
        }
        files.forEach(f => { const on = !!pred(f); if (f.wanted !== on) list.toggled(f.index, on) })
    }

    readonly property var kindNames: ({ video: qsTr("视频"), audio: qsTr("音频"), image: qsTr("图片"),
        document: qsTr("文档"), archive: qsTr("压缩包"), app: qsTr("程序"), disc: qsTr("镜像"), code: qsTr("代码"),
        torrent: qsTr("种子"), file: qsTr("其他") })
    // [{ kind, count }] by count, only when the files are of more than one kind
    readonly property var kinds: {
        const n = {}
        files.forEach(f => { const k = HxUtil.fileKind(f.path); n[k] = (n[k] || 0) + 1 })
        const out = Object.keys(n).map(k => ({ kind: k, count: n[k] })).sort((a, b) => b.count - a.count)
        return out.length > 1 ? out : []
    }
    readonly property int smallCount: files.filter(f => f.size >= 0 && f.size < smallFile).length
    function onlyKind(k) { return files.length > 0 && files.every(f => f.wanted === (HxUtil.fileKind(f.path) === k)) }
    readonly property bool skippingSmall: smallCount > 0 && files.every(f => f.wanted === !(f.size >= 0 && f.size < smallFile))

    readonly property bool asTree: selectable && !showProgress
    spacing: Theme.space2

    // order[t]: the position in files of the tree's file t (biggest first when sortBySize).
    function orderOf(fs) {
        const o = fs.map((f, i) => i)
        if (sortBySize) o.sort((a, b) => (fs[b].size - fs[a].size) || (a - b))
        return o
    }
    // the root folder every path shares, with its slash, or ""
    function rootOf(fs) {
        if (!stripRoot || fs.length < 2) return ""
        const first = String(fs[0].path).split("/")
        if (first.length < 2) return ""
        const root = first[0] + "/"
        return fs.every(f => String(f.path).indexOf(root) === 0 && String(f.path).length > root.length) ? root : ""
    }
    // FileTreeSelector indexes files by position; ours carry their own index.
    function syncTree() {
        if (!asTree) return
        tree.syncing = true   // a new file list checks every file; that is not the user unchecking
        const o = orderOf(files), root = rootOf(files)
        const paths = o.map(p => files[p].path).join("\n")
        if (paths !== tree.lastPaths) {
            tree.lastPaths = paths
            const shown = o.map(p => ({ path: String(files[p].path).slice(root.length), size: Math.max(0, files[p].size) }))
            // files next to folders at the top: keep the folders closed so the top files (the big one) stay in view
            const nested = shown.filter(f => f.path.indexOf("/") >= 0).length
            tree.expandLimit = nested > 0 && nested < shown.length ? 0 : 200
            tree.files = shown
        }
        const want = []
        o.forEach((p, t) => { if (files[p].wanted) want.push(t) })
        if (JSON.stringify(want) !== JSON.stringify(tree.checkedFiles)) tree.checkedFiles = want
        tree.syncing = false
    }
    onFilesChanged: syncTree()
    onAsTreeChanged: syncTree()
    Component.onCompleted: syncTree()

    Flow {
        Layout.fillWidth: true
        visible: list.asTree && list.quickPicks && (list.kinds.length > 0 || (list.smallCount > 0 && list.smallCount < list.files.length))
        spacing: Theme.space1
        Repeater {
            model: list.kinds
            Tag {
                required property var modelData
                text: qsTr("仅%1 %2").arg(list.kindNames[modelData.kind] || modelData.kind).arg(modelData.count)
                iconName: Fmt.fileIcon("x." + ({ video: "mp4", audio: "mp3", image: "png", archive: "zip", document: "txt" })[modelData.kind])
                selected: list.onlyKind(modelData.kind)
                onClicked: selected ? list.setAll(true) : list.selectWhere(f => HxUtil.fileKind(f.path) === modelData.kind)
            }
        }
        Tag {
            visible: list.smallCount > 0 && list.smallCount < list.files.length
            text: qsTr("跳过小于 %1 的 %2 个文件").arg(HxUtil.formatBytes(list.smallFile)).arg(list.smallCount)
            iconName: "filter"
            selected: list.skippingSmall
            onClicked: selected ? list.setAll(true) : list.selectWhere(f => !(f.size >= 0 && f.size < list.smallFile))
        }
    }

    FileTreeSelector {
        id: tree
        objectName: "tree"
        property string lastPaths: ""
        property bool syncing: false
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 120
        visible: list.asTree
        onCheckedFilesChanged: {
            if (syncing) return
            const on = new Set(checkedFiles)
            list.orderOf(list.files).forEach((p, t) => { const f = list.files[p]; if (f.wanted !== on.has(t)) list.toggled(f.index, on.has(t)) })
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: list.selectable && !list.asTree
        spacing: Theme.space2
        Text {
            Layout.fillWidth: true
            text: qsTr("已选 %1 / %2 个文件 · %3 / %4").arg(list.wantedFiles.length).arg(list.files.length)
                  .arg(HxUtil.formatBytes(list.wantedSize)).arg(HxUtil.formatBytes(list.totalSize))
            color: Theme.mutedForeground
            font.pixelSize: Theme.fontSmall
            font.features: { "tnum": 1 }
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
        model: list.files.length   // a count: files is a new array on every progress update (#28)
        spacing: 2
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        delegate: Item {
            id: fileRow
            required property int index
            readonly property var modelData: list.files[index] || ({})
            width: ListView.view.width
            height: 36
            HoverHandler { id: rowHover }
            Rectangle { anchors.fill: parent; radius: Theme.radiusSm; color: Theme.hover; visible: rowHover.hovered }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.space2
                anchors.rightMargin: Theme.space2
                spacing: Theme.space3
                ToggleSwitch {
                    visible: list.selectable
                    checked: !!fileRow.modelData.wanted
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
