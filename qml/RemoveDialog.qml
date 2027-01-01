// RemoveDialog: confirm removing tasks. What happens to data depends on whether a task is finished:
//   unfinished: its partial data is only useful to that task, so it is always deleted (no switch);
//   finished (completed / seeding): the files stay on disk unless the switch, off by default, is turned on.
// A mixed selection removes each group its own way (two app.remove calls). D toggles the switch.
import QtQuick
import QtQuick.Controls.Basic as B
import QtQuick.Layouts
import HxUi

ConfirmDialog {
    id: dlg
    parent: B.Overlay.overlay
    dialogWidth: 460
    property var ids: []
    property var tasks: []          // app.tasks.get() of each id
    property alias deleteFilesChecked: deleteFiles.checked
    signal removed(int count)
    function ask(list) {
        ids = list
        tasks = list.map(id => app.tasks.get(id)).filter(t => t && t.id !== undefined)
        deleteFiles.checked = false
        open()
    }
    function isFinished(t) { return t.state === "completed" || t.state === "seeding" }
    function bytesOf(list) { return list.reduce((s, t) => s + Math.max(0, t.done || 0), 0) }
    readonly property var finished: tasks.filter(t => isFinished(t))
    readonly property var unfinished: tasks.filter(t => !isFinished(t))
    readonly property real finishedBytes: bytesOf(finished)
    readonly property real partialBytes: bytesOf(unfinished)
    readonly property string names: tasks.length === 1 ? qsTr("「%1」").arg(tasks[0].name)
        : qsTr("「%1」等 %2 个任务").arg(tasks.length ? tasks[0].name : "").arg(ids.length)
    readonly property string partialText: partialBytes > 0 ? qsTr("已下载的 %1 临时数据会被删除").arg(HxUtil.formatBytes(partialBytes))
                                                           : qsTr("还没有下载任何数据")
    function remove() {
        if (unfinished.length) app.remove(unfinished.map(t => t.id), true)
        if (finished.length) app.remove(finished.map(t => t.id), deleteFiles.checked)
        dlg.removed(ids.length)
    }

    title: ids.length > 1 ? qsTr("删除 %1 个任务？").arg(ids.length) : qsTr("删除任务？")
    text: !finished.length ? (unfinished.length > 1 ? qsTr("%1会从列表移除。它们还没下载完，%2。") : qsTr("%1会从列表移除。任务还没下载完，%2。"))
                             .arg(names).arg(partialText)
        : !unfinished.length ? qsTr("%1会从列表移除。").arg(names)
        : qsTr("%1会从列表移除。其中 %2 个还没下载完，%3。").arg(names).arg(unfinished.length).arg(partialText)
    confirmText: finished.length && deleteFiles.checked ? qsTr("删除任务和文件") : qsTr("删除任务")
    danger: true
    onAccepted: remove()

    Shortcut { sequence: "D"; enabled: dlg.visible && dlg.finished.length > 0; onActivated: deleteFiles.toggle() }

    Rectangle {
        Layout.fillWidth: true
        visible: dlg.finished.length > 0
        implicitHeight: fileRow.implicitHeight + Theme.space3 * 2
        radius: Theme.radiusMd
        color: deleteFiles.checked ? Theme.destructiveSoft : Theme.muted
        border.color: deleteFiles.checked ? Theme.destructive : Theme.border
        Behavior on color { ColorAnimation { duration: Theme.durFast } }
        RowLayout {
            id: fileRow
            anchors.fill: parent
            anchors.margins: Theme.space3
            spacing: Theme.space3
            Icon {
                name: deleteFiles.checked ? "trash-2" : "hard-drive"
                size: 18
                color: deleteFiles.checked ? Theme.destructive : Theme.mutedForeground
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                TapHandler { onTapped: deleteFiles.toggle() }
                Text {
                    text: dlg.unfinished.length ? qsTr("同时删除已完成任务的文件") : qsTr("同时删除文件")
                    color: Theme.foreground
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: deleteFiles.checked
                          ? qsTr("磁盘上的 %1 会被永久删除，无法恢复").arg(HxUtil.formatBytes(dlg.finishedBytes))
                          : qsTr("文件保留在磁盘上（%1），只删除任务").arg(HxUtil.formatBytes(dlg.finishedBytes))
                    color: deleteFiles.checked ? Theme.destructive : Theme.mutedForeground
                    font.pixelSize: Theme.fontSmall
                }
            }
            ToggleSwitch { id: deleteFiles }
        }
    }
}
